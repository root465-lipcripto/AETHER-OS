#include "nvme.h"
#include "lapic.h"
#include "memory.h"
#include "pci.h"
#include "vm.h"
#include "virtio_pci.h"

#ifndef AETHER_TEST_NVME_NO_MSIX
#define AETHER_TEST_NVME_NO_MSIX 0
#endif

/* One admin queue, one I/O queue, one outstanding command per queue. */
#define DEPTH 16u
#define PAGE_SIZE 4096u
#define DATA_PAGE_INDEX 4u
#define DATA_PAGES 4u
#define PRP_LIST_PAGE_INDEX (DATA_PAGE_INDEX + DATA_PAGES)
#define PAGES (PRP_LIST_PAGE_INDEX + 1u)
#define MAX_SECTORS (DATA_PAGES * (PAGE_SIZE / 512u))
#define SPINS 100000000u
#define SYNC_OWNER (UINT64_MAX - 1u)
#define CC 0x14u
#define CSTS 0x1cu
#define AQA 0x24u
#define ASQ 0x28u
#define ACQ 0x30u

struct command { uint32_t dw[16]; };
struct completion {
    uint32_t result, reserved;
    uint16_t sq_head, sq_id, cid, status;
};
_Static_assert(sizeof(struct command) == 64, "NVMe submission entry");
_Static_assert(sizeof(struct completion) == 16, "NVMe completion entry");

struct queue {
    struct command *sq;
    volatile struct completion *cq;
    volatile uint32_t *sq_db, *cq_db;
    uint16_t id, tail, head, cid;
    uint8_t phase;
};
static struct queue adminq, ioq;
static struct aether_virtio_pci irq_transport;
static uintptr_t regs;
static uint64_t bar_base, bar_size;
static uint64_t dma, capacity, owner;
static uint32_t lba_size, nsid;
static bool ready, quarantined, pending, done, success, reading, read_only;
static bool irq_active, irq_unavailable;
static size_t transfer_bytes;
#if AETHER_TEST_NVME_FAULT != 0
static unsigned pending_opcode;
#endif
#if AETHER_TEST_NVME_DELAY == 1
static unsigned hold_ticks;
#endif
static char model[41];
static const char *error;
static struct aether_pci_device controller;
static struct aether_pci_device bound_controller;
static uint64_t bound_capacity;
static uint32_t bound_nsid, bound_lba_size;
static uint8_t serial[20], bound_serial[20];
static bool bound;
static uint16_t original_command;
static bool command_changed;

static uint32_t reg32(unsigned off) { return *(volatile uint32_t *)(regs + off); }
static void put32(unsigned off, uint32_t value) { *(volatile uint32_t *)(regs + off) = value; }
static void put64(unsigned off, uint64_t value) {
    put32(off, (uint32_t)value);
    put32(off + 4u, (uint32_t)(value >> 32));
}
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
        (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static uint8_t *data_page(void) {
    return (uint8_t *)(uintptr_t)(dma + DATA_PAGE_INDEX * PAGE_SIZE);
}
static void zero(uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) p[i] = 0; }
static void copy(uint8_t *dst, const uint8_t *src, size_t n) {
    for (size_t i = 0; i < n; ++i) dst[i] = src[i];
}
static bool wait_ready(bool expected) {
    for (unsigned i = 0; i < SPINS; ++i) {
        uint32_t status = reg32(CSTS);
        if ((status & 1u) == (unsigned)expected) return true;
        if (expected && (status & 2u)) return false;
        __asm__ volatile("pause");
    }
    return false;
}
/* Do not release any DMA pages until the controller acknowledges disable. */
static bool disable(void) {
    ready = false;
    irq_active = false;
    if (irq_transport.msix_cap) {
        aether_virtio_pci_msix_mask(&irq_transport);
        aether_virtio_pci_msix_disable(&irq_transport);
    }
    if (!regs) return true;
    put32(CC, reg32(CC) & ~1u);
    if (!wait_ready(false)) { quarantined = true; return false; }
    pending = done = false;
    owner = 0;
    return true;
}
static void release(void) {
    if (dma) {
        for (unsigned i = 0; i < PAGES; ++i) (void)aether_page_free(dma + i * 4096u);
        dma = 0;
    }
    if (command_changed) {
        (void)aether_pci_write_config16(&controller, 4, original_command);
        command_changed = false;
    }
}
/* Returns 0 while pending, 1 for success, -1 for a command error and -2
   for a malformed completion. Never reuse a queue after malformed DMA. */
static int collect(struct queue *q) {
    volatile struct completion *c = &q->cq[q->head];
    uint16_t status = c->status;
    if ((status & 1u) != q->phase) return 0;
    __asm__ volatile("lfence" ::: "memory");
    if (c->cid != q->cid || c->sq_id != q->id || c->sq_head >= DEPTH) return -2;
    bool ok = (status >> 1) == 0;
    if (++q->head == DEPTH) { q->head = 0; q->phase ^= 1u; }
    *q->cq_db = q->head;
    return ok ? 1 : -1;
}
static void submit(struct queue *q, struct command *cmd) {
    ++q->cid;
    cmd->dw[0] = (cmd->dw[0] & 0xffffu) | (uint32_t)q->cid << 16;
    q->sq[q->tail] = *cmd;
    if (++q->tail == DEPTH) q->tail = 0;
    __asm__ volatile("sfence" ::: "memory");
    *q->sq_db = q->tail;
}
static bool admin(struct command *cmd) {
    submit(&adminq, cmd);
    for (unsigned i = 0; i < SPINS; ++i) {
        int result = collect(&adminq);
        if (result) return result > 0;
        __asm__ volatile("pause");
    }
    return false;
}
static void setup_queue(struct queue *q, unsigned id, uint64_t sq, uint64_t cq,
                         uintptr_t sq_db, uintptr_t cq_db) {
    *q = (struct queue){.sq = (struct command *)(uintptr_t)sq,
        .cq = (volatile struct completion *)(uintptr_t)cq,
        .sq_db = (volatile uint32_t *)sq_db, .cq_db = (volatile uint32_t *)cq_db,
        .id = (uint16_t)id, .phase = 1};
}
static bool identify(uint32_t namespace_id, uint32_t cns) {
    zero(data_page(), 4096);
    struct command cmd = {0};
    cmd.dw[0] = 0x06; cmd.dw[1] = namespace_id;
    cmd.dw[6] = (uint32_t)(dma + 4u * 4096u);
    cmd.dw[7] = (uint32_t)((dma + 4u * 4096u) >> 32);
    cmd.dw[10] = cns;
    return admin(&cmd);
}
static bool nvm_namespace(void) {
    /* Namespace identification descriptors may include a command-set ID.
       Reject non-NVM namespaces before issuing any data commands. */
    if (reg32(8) < 0x00010300u) return true;
    if (!identify(nsid, 3)) return false;
    const uint8_t *data = data_page();
    for (unsigned off = 0; off + 4u <= 4096u;) {
        unsigned type = data[off], length = data[off + 1u];
        if (!type || !length) return !type && !length;
        if (length > 4096u - off - 4u) return false;
        if (type == 4u && (length != 1u || data[off + 4u] != 0)) return false;
        off += 4u + length;
    }
    return false;
}
static bool start_controller(void) {
    error = "controller capabilities";
    uint32_t caplo = reg32(0), caphi = reg32(4);
    if ((caplo & 0xffffu) + 1u < DEPTH || !(caphi & (1u << 5)) ||
        ((caphi >> 16) & 15u) != 0) return false;
    unsigned stride = 4u << (caphi & 15u);
    uintptr_t db[4];
    for (unsigned i = 0; i < 4; ++i) {
        uint64_t offset = 0x1000u + (uint64_t)i * stride;
        if (offset > bar_size || 4u > bar_size - offset ||
            !aether_vm_map_mmio(bar_base + offset, 4, &db[i])) return false;
    }
    error = "controller disable";
    if (!disable()) return false;
    error = "DMA allocation";
    if (!dma) dma = aether_page_alloc_contiguous(PAGES);
    if (!dma) return false;
    zero((uint8_t *)(uintptr_t)dma, PAGES * 4096u);
    setup_queue(&adminq, 0, dma, dma + 4096u, db[0], db[1]);
    setup_queue(&ioq, 1, dma + 8192u, dma + 12288u, db[2], db[3]);
    bool irq_prepared = false;
#if AETHER_TEST_NVME_NO_MSIX == 1
    irq_unavailable = true;
#else
    uint8_t irq_destination = aether_lapic_id();
    if (!irq_unavailable && aether_lapic_timer_active() && irq_destination != 0xff) {
        irq_prepared = aether_virtio_pci_msix_prepare(
            &irq_transport, &controller, irq_destination, AETHER_NVME_VECTOR);
        if (!irq_prepared) irq_unavailable = true;
    }
#endif
    put32(AQA, (DEPTH - 1u) | ((DEPTH - 1u) << 16));
    put64(ASQ, dma); put64(ACQ, dma + 4096u);
    __asm__ volatile("sfence" ::: "memory");
    /* NVM command set, 4 KiB pages, 64-byte SQ entries and 16-byte CQ entries. */
    put32(CC, (6u << 16) | (4u << 20) | 1u);
    error = "controller enable";
    if (!wait_ready(true)) return false;
    error = "identify controller";
    if (!identify(0, 1)) return false;
    for (unsigned i = 0; i < sizeof(serial); ++i) serial[i] = data_page()[4u + i];
#if AETHER_TEST_NVME_FAULT == 2
    if (bound) serial[0] ^= 1u;
#endif
    for (unsigned i = 0; i < 40; ++i) {
        uint8_t c = data_page()[24u + i];
        model[i] = c >= 32 && c <= 126 ? (char)c : ' ';
    }
    model[40] = 0;
    error = "identify namespace list";
    if (!identify(0, 2)) return false;
    nsid = le32(data_page());
    error = "identify namespace";
    if (!nsid || nsid == UINT32_MAX || !identify(nsid, 0)) return false;
    error = "namespace format";
    uint8_t *ns = data_page();
    unsigned format = ns[26] & 15u;
    if ((ns[26] & 0x60u) || format > ns[25] || (ns[29] & 7u)) return false;
    const uint8_t *lbaf = ns + 128u + format * 4u;
    if (lbaf[0] || lbaf[1] || (lbaf[2] != 9 && lbaf[2] != 12)) return false;
    lba_size = 1u << lbaf[2];
    uint64_t blocks = le64(ns);
    if (!blocks || !le64(ns + 8) || blocks > UINT64_MAX / (lba_size / 512u)) return false;
    capacity = blocks * (lba_size / 512u);
    read_only = (ns[99] & 1u) != 0;

    error = "device identity changed";
    if (bound) {
        if (nsid != bound_nsid || capacity != bound_capacity || lba_size != bound_lba_size)
            return false;
        for (unsigned i = 0; i < sizeof(serial); ++i)
            if (serial[i] != bound_serial[i]) return false;
    }
    error = "namespace command set";
    if (!nvm_namespace()) return false;
    error = "create I/O queues";
    struct command cmd = {0};
    cmd.dw[0] = 0x05; /* Create I/O completion queue, physically contiguous. */
    cmd.dw[6] = (uint32_t)(dma + 12288u);
    cmd.dw[7] = (uint32_t)((dma + 12288u) >> 32);
    cmd.dw[10] = 1u | ((DEPTH - 1u) << 16);
    cmd.dw[11] = 1u | (irq_prepared ? 2u : 0u); /* PC, IEN, IV=0 */
    if (!admin(&cmd)) return false;
    cmd = (struct command){0};
    cmd.dw[0] = 0x01; /* Create I/O submission queue, paired with CQ 1. */
    cmd.dw[6] = (uint32_t)(dma + 8192u);
    cmd.dw[7] = (uint32_t)((dma + 8192u) >> 32);
    cmd.dw[10] = 1u | ((DEPTH - 1u) << 16); cmd.dw[11] = 1u | (1u << 16);
    if (!admin(&cmd)) return false;
    ready = true;
    if (irq_prepared && aether_virtio_pci_msix_enable(&irq_transport)) {
        irq_active = true;
        irq_unavailable = false;
    } else if (irq_prepared) {
        aether_virtio_pci_msix_disable(&irq_transport);
        irq_unavailable = true;
    }
    if (!bound) {
        bound_controller = controller;
        bound_nsid = nsid; bound_capacity = capacity; bound_lba_size = lba_size;
        for (unsigned i = 0; i < sizeof(serial); ++i) bound_serial[i] = serial[i];
        bound = true;
    }
    error = 0;
    return true;
}

bool aether_nvme_init_next(uint32_t *cursor) {
    if (!cursor) return false;
    if (ready) return true;
    if (quarantined) return false;
    error = bound ? "bound controller unavailable" : 0;
    for (uint32_t i = *cursor; i < aether_pci_count(); ++i) {
        *cursor = i + 1u;
        struct aether_pci_device dev;
        if (!aether_pci_get(i, &dev) || dev.class_code != 1 || dev.subclass != 8 ||
            dev.programming_interface != 2) continue;
        if (bound && (dev.bus != bound_controller.bus || dev.device != bound_controller.device ||
                      dev.function != bound_controller.function ||
                      dev.vendor_id != bound_controller.vendor_id ||
                      dev.device_id != bound_controller.device_id)) continue;
        error = "PCI BAR or command";
        uint64_t base, size;
        uint32_t command;
        if (!aether_pci_memory_bar(&dev, 0, &base, &size) || size < 0x2000u ||
            base > UINT64_MAX - size ||
            !aether_pci_read_config32(&dev, 4, &command) ||
            !aether_vm_map_mmio(base, 0x1000u, &regs)) continue;
        controller = dev; bar_base = base; bar_size = size;
        original_command = (uint16_t)command;
        if (!aether_pci_write_config16(&dev, 4, original_command | 6u)) continue;
        command_changed = true;
        if (start_controller()) return true;
        if (!disable()) return false;
        release();
        regs = 0;
    }
    return false;
}
bool aether_nvme_init(void) {
    uint32_t cursor = 0;
    return aether_nvme_init_next(&cursor);
}
bool aether_nvme_discard_probe(void) {
    if (quarantined || !disable()) return false;
    release();
    regs = 0;
    bound = false;
    error = 0;
    return true;
}

bool aether_nvme_recover(void) {
    if (ready || quarantined) return false;
    return aether_nvme_init();
}
uint64_t aether_nvme_sector_count(void) { return ready ? capacity : 0; }
uint32_t aether_nvme_lba_size(void) { return ready ? lba_size : 0; }
const char *aether_nvme_model(void) { return ready ? model : ""; }
const char *aether_nvme_error(void) { return error ? error : ""; }
bool aether_nvme_flush_supported(void) { return ready && !read_only; }
bool aether_nvme_irq_active(void) { return ready && irq_active; }
bool aether_nvme_handle_irq(void) {
    if (!aether_nvme_irq_active() || !pending) return false;
    aether_nvme_poll();
    return done;
}

static int begin(uint64_t token, uint64_t sector, size_t count, const void *input,
                 unsigned opcode) {
    if (!token || !ready || (opcode == 1 && (!input || read_only))) return -1;
    if (opcode != 0) {
        if (!count || count > MAX_SECTORS || sector >= capacity || count > capacity - sector ||
            (sector % (lba_size / 512u)) || (count % (lba_size / 512u))) return -1;
    } else if (read_only) return -1;
    if (owner || pending) return 0;
    transfer_bytes = count * 512u;
    struct command cmd = {0};
    cmd.dw[0] = opcode; cmd.dw[1] = nsid;
    if (opcode != 0) {
        uint64_t lba = sector / (lba_size / 512u);
        uint64_t prp1 = (uint64_t)(uintptr_t)data_page();
        cmd.dw[6] = (uint32_t)prp1;
        cmd.dw[7] = (uint32_t)(prp1 >> 32);
        size_t pages = (transfer_bytes + PAGE_SIZE - 1u) / PAGE_SIZE;
        if (pages == 2u) {
            uint64_t prp2 = dma + (DATA_PAGE_INDEX + 1u) * PAGE_SIZE;
            cmd.dw[8] = (uint32_t)prp2;
            cmd.dw[9] = (uint32_t)(prp2 >> 32);
        } else if (pages > 2u) {
            uint64_t *prp_list = (uint64_t *)(uintptr_t)(dma + PRP_LIST_PAGE_INDEX * PAGE_SIZE);
            for (size_t i = 1; i < pages; ++i)
                prp_list[i - 1u] = dma + (DATA_PAGE_INDEX + i) * PAGE_SIZE;
            uint64_t prp2 = (uint64_t)(uintptr_t)prp_list;
            cmd.dw[8] = (uint32_t)prp2;
            cmd.dw[9] = (uint32_t)(prp2 >> 32);
        }
        cmd.dw[10] = (uint32_t)lba; cmd.dw[11] = (uint32_t)(lba >> 32);
        cmd.dw[12] = (uint32_t)(count / (lba_size / 512u) - 1u);
    }
    if (opcode == 1) copy(data_page(), input, transfer_bytes);
    owner = token; reading = opcode == 2; pending = true; done = success = false;
#if AETHER_TEST_NVME_FAULT != 0
    pending_opcode = opcode;
#endif
#if AETHER_TEST_NVME_DELAY == 1
    if (token != SYNC_OWNER) hold_ticks = 25;
#endif
    submit(&ioq, &cmd);
    return 1;
}
int aether_nvme_async_start(uint64_t token, uint64_t sector, size_t count) {
    return begin(token, sector, count, 0, 2);
}
int aether_nvme_async_write(uint64_t token, uint64_t sector, const void *data, size_t count) {
    return begin(token, sector, count, data, 1);
}
int aether_nvme_async_flush(uint64_t token) { return begin(token, 0, 0, 0, 0); }
void aether_nvme_poll(void) {
    if (!ready || !pending) return;
#if AETHER_TEST_NVME_DELAY == 1
    if (hold_ticks) { --hold_ticks; return; }
#endif
    int result = (reg32(CSTS) & 2u) ? -2 : collect(&ioq);
    if (!result) return;
#if AETHER_TEST_NVME_FAULT != 0
    static bool injected;
    /* Model a controller failure after the first data write completes. */
    if (!injected && result > 0 && pending_opcode == 1) {
        injected = true;
        result = -2;
    }
#endif
    if (result == -2) {
        uint64_t token = owner;
        bool was_read = reading;
        if (disable()) { release(); regs = 0; }
        /* Report failure to the owner even when reset could not be confirmed.
           In that case DMA remains quarantined and cannot be reused. */
        owner = token;
        reading = was_read;
    }
    pending = false; done = true; success = result > 0;
}
bool aether_nvme_async_available(uint64_t token) {
    return !ready || (owner == token && done) || (!owner && !pending);
}
bool aether_nvme_async_reassign(uint64_t token, uint64_t new_owner) {
    if (!token || !new_owner || (owner && owner != token)) return false;
    if (owner == token) owner = new_owner;
    return true;
}
int aether_nvme_async_finish(uint64_t token) {
    if (!token || token != owner || reading) return -1;
    if (!done) return 0;
    bool ok = success;
    owner = 0; done = success = false;
    return ok ? 1 : -1;
}
int aether_nvme_async_take(uint64_t token, size_t offset, void *out, size_t length) {
    if (!token || token != owner || !reading || !out || offset > transfer_bytes ||
        length > transfer_bytes - offset) return -1;
    if (!done) return 0;
    bool ok = success;
    if (ok) copy(out, data_page() + offset, length);
    owner = 0; done = success = false;
    return ok ? 1 : -1;
}
void aether_nvme_async_cancel(uint64_t token) {
    if (!token || token != owner) return;
    aether_nvme_poll();
    if (pending) {
        /* Reset before reusing DMA. An uncompleted write has an uncertain outcome. */
        if (!disable()) { owner = 0; pending = done = success = false; return; }
        release();
        regs = 0;
        (void)aether_nvme_init();
    }
    owner = 0; done = success = false;
}
static bool sync_wait(bool read, void *out) {
    for (unsigned i = 0; i < SPINS; ++i) {
        aether_nvme_poll();
        if (done)
            return read ? aether_nvme_async_take(SYNC_OWNER, 0, out, transfer_bytes) > 0 :
                          aether_nvme_async_finish(SYNC_OWNER) > 0;
        __asm__ volatile("pause");
    }
    aether_nvme_async_cancel(SYNC_OWNER);
    return false;
}
bool aether_nvme_read_sectors(uint64_t sector, void *data, size_t count) {
    return data && aether_nvme_async_start(SYNC_OWNER, sector, count) > 0 && sync_wait(true, data);
}
bool aether_nvme_write_sectors(uint64_t sector, const void *data, size_t count) {
    return aether_nvme_async_write(SYNC_OWNER, sector, data, count) > 0 && sync_wait(false, 0);
}
bool aether_nvme_flush(void) {
    return aether_nvme_async_flush(SYNC_OWNER) > 0 && sync_wait(false, 0);
}
