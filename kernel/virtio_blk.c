#include "virtio_blk.h"

#include "memory.h"
#include "pci.h"
#include "virtio_pci.h"
#include "lapic.h"

#define VIRTIO_VENDOR 0x1af4u
#define VIRTIO_BLK_LEGACY 0x1001u
#define VIRTIO_BLK_MODERN 0x1042u
#define VIRTQ_ALIGN 4096u
#define VIRTIO_TIMEOUT 100000000u
#define DESC_NEXT 1u
#define DESC_WRITE 2u
#define STATUS_ACK 1u
#define STATUS_DRIVER 2u
#define STATUS_DRIVER_OK 4u
#define VIRTIO_BLK_F_RO (1u << 5)
#define VIRTIO_BLK_F_FLUSH (1u << 9)

struct virtq_desc { uint64_t address; uint32_t length; uint16_t flags; uint16_t next; };
struct virtq_used_elem { uint32_t id; uint32_t length; };
struct virtio_blk_header { uint32_t type; uint32_t reserved; uint64_t sector; };
_Static_assert(sizeof(struct virtq_desc) == 16, "VirtIO descriptor layout");

static uint16_t io_base;
static uint16_t queue_size;
static uint64_t capacity_sectors;
static uint64_t queue_physical;
static uint32_t queue_pages;
static uint16_t last_used;
static bool ready;
static bool read_only;
static bool flush_supported;
static bool modern;
/* A failed reset leaves device DMA ownership unknown. Never reuse its memory. */
static bool quarantined;
static bool bound;
static struct aether_pci_device bound_device;
static struct aether_virtio_pci transport;
static struct virtio_blk_header request_header __attribute__((aligned(16)));
static volatile uint8_t request_status __attribute__((aligned(16)));
/* The device never receives a pointer into a caller's stack or buffer. */
static uint8_t request_data[32u * 512u] __attribute__((aligned(16)));
static uint8_t cache_data[32u * 512u] __attribute__((aligned(16)));
static uint8_t async_data[32u * 512u] __attribute__((aligned(16)));
static bool pending, pending_prefetch, pending_async, cached;
static bool async_done, async_ok, async_read, irq_active, msix_unavailable, destination_set;
static uint64_t async_owner;
static size_t async_bytes;
static uint8_t irq_destination;
static uint64_t cached_sector;
static size_t cached_count;
static uint32_t pending_length;
static uint16_t pending_index;
static unsigned pending_ticks;
#if AETHER_TEST_STORAGE_WAIT == 1 || AETHER_TEST_JOURNAL_HOLD != 0
static unsigned test_hold_ticks;
#endif
#if AETHER_TEST_VIRTIO_BLK == 2
static bool inject_timeout, inject_reset_failure;
#endif

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}
static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static inline uint16_t inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static volatile uint16_t *avail_index(void) {
    return (volatile uint16_t *)(uintptr_t)(queue_physical +
        (uint64_t)queue_size * sizeof(struct virtq_desc) + 2u);
}
static volatile uint16_t *avail_ring(void) {
    return (volatile uint16_t *)(uintptr_t)(queue_physical +
        (uint64_t)queue_size * sizeof(struct virtq_desc) + 4u);
}
static volatile uint16_t *used_index(void) {
    uint64_t offset = ((uint64_t)queue_size * sizeof(struct virtq_desc) +
        6u + (uint64_t)queue_size * 2u + VIRTQ_ALIGN - 1u) &
        ~(uint64_t)(VIRTQ_ALIGN - 1u);
    return (volatile uint16_t *)(uintptr_t)(queue_physical + offset + 2u);
}
static volatile struct virtq_used_elem *used_ring(void) {
    return (volatile struct virtq_used_elem *)((uintptr_t)used_index() + 2u);
}

/* Called under the kernel lock. Reclaim queues only after reset is acknowledged. */
static bool stop_device(void) {
    ready = false;
    pending = pending_prefetch = pending_async = cached = irq_active = false;
    if (async_owner) {
        async_done = true;
        async_ok = false;
    }
    if (modern) aether_virtio_pci_msix_mask(&transport);
    bool stopped = false;
#if AETHER_TEST_VIRTIO_BLK == 2
    if (inject_reset_failure) {
        quarantined = true;
        return false;
    }
#endif
    if (modern) stopped = aether_virtio_pci_reset(&transport);
    else if (io_base) {
        outb(io_base + 0x12u, 0);
        for (uint32_t i = 0; i < VIRTIO_TIMEOUT && inb(io_base + 0x12u); ++i) { }
        stopped = inb(io_base + 0x12u) == 0;
    }
    if (!stopped) {
        quarantined = true;
        return false;
    }
    if (modern) aether_virtio_pci_msix_disable(&transport);
    if (queue_physical)
        for (uint32_t i = 0; i < queue_pages; ++i)
            (void)aether_page_free(queue_physical + (uint64_t)i * AETHER_PAGE_SIZE);
    queue_physical = 0;
    queue_pages = queue_size = last_used = 0;
    capacity_sectors = 0;
    return true;
}

static bool legacy_init(const struct aether_pci_device *device) {
    struct aether_pci_device dev = *device;
    uint32_t bar, command_status;
    if (!aether_pci_read_config32(&dev, 0x10, &bar) || (bar & 1u) == 0 ||
        !aether_pci_read_config32(&dev, 0x04, &command_status)) return false;
    io_base = (uint16_t)(bar & 0xfffcu);
    if (io_base == 0 || io_base > 0xff00u) return false;
    if (!aether_pci_write_config16(&dev, 0x04,
        (uint16_t)command_status | 0x0005u)) return false; /* I/O + bus master */

    outb(io_base + 0x12u, 0);
    for (uint32_t spin = 0; spin < VIRTIO_TIMEOUT && inb(io_base + 0x12u) != 0; ++spin) { }
    if (inb(io_base + 0x12u) != 0) return false;
    outb(io_base + 0x12u, STATUS_ACK | STATUS_DRIVER);
    uint32_t host_features = inl(io_base);
    read_only = (host_features & VIRTIO_BLK_F_RO) != 0;
    flush_supported = (host_features & VIRTIO_BLK_F_FLUSH) != 0;
    outl(io_base + 0x04u, host_features & (VIRTIO_BLK_F_RO | VIRTIO_BLK_F_FLUSH));
    outw(io_base + 0x0eu, 0);
    queue_size = inw(io_base + 0x0cu);
    if (queue_size < 3u || queue_size > 256u ||
        (queue_size & (queue_size - 1u)) != 0) return false;

    uint64_t desc_bytes = (uint64_t)queue_size * 16u;
    uint64_t avail_end = desc_bytes + 6u + (uint64_t)queue_size * 2u;
    uint64_t used_offset = (avail_end + VIRTQ_ALIGN - 1u) & ~(uint64_t)(VIRTQ_ALIGN - 1u);
    uint64_t total = used_offset + 6u + (uint64_t)queue_size * 8u;
    queue_pages = (uint32_t)((total + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
    queue_physical = aether_page_alloc_contiguous(queue_pages);
    if (!queue_physical || queue_physical / VIRTQ_ALIGN > UINT32_MAX) return false;
    *(volatile uint16_t *)(uintptr_t)(queue_physical + desc_bytes) = 1u;
    outl(io_base + 0x08u, (uint32_t)(queue_physical / VIRTQ_ALIGN));
    uint32_t cap_low = inl(io_base + 0x14u);
    uint32_t cap_high = inl(io_base + 0x18u);
    capacity_sectors = ((uint64_t)cap_high << 32) | cap_low;
    if (capacity_sectors == 0) return false;
    last_used = 0;
    outb(io_base + 0x12u, STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK);
    if ((inb(io_base + 0x12u) & (STATUS_ACK | STATUS_DRIVER_OK)) !=
        (STATUS_ACK | STATUS_DRIVER_OK)) return false;
    ready = true;
    return true;
}

static bool modern_init(void) {
    uint32_t features;
    if (!aether_virtio_pci_begin(&transport, VIRTIO_BLK_F_RO | VIRTIO_BLK_F_FLUSH, &features))
        return false;
    read_only = (features & VIRTIO_BLK_F_RO) != 0;
    flush_supported = (features & VIRTIO_BLK_F_FLUSH) != 0;
    queue_size = aether_virtio_pci_queue_size(&transport, 0);
    if (queue_size > 256u) queue_size = 256u;
    if (queue_size < 4u || (queue_size & (queue_size - 1u)) ||
        !aether_virtio_pci_config64(&transport, &capacity_sectors) || !capacity_sectors)
        goto failed;
    uint64_t descriptors = (uint64_t)queue_size * 16u;
    uint64_t used = (descriptors + 6u + (uint64_t)queue_size * 2u + VIRTQ_ALIGN - 1u) &
                    ~(uint64_t)(VIRTQ_ALIGN - 1u);
    uint64_t bytes = used + 6u + (uint64_t)queue_size * 8u;
    queue_pages = (uint32_t)((bytes + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
    queue_physical = aether_page_alloc_contiguous(queue_pages);
    if (!queue_physical) goto failed;
    *(volatile uint16_t *)(uintptr_t)(queue_physical + descriptors) = 1u;
    if (!destination_set && aether_lapic_timer_active()) {
        irq_destination = aether_lapic_id();
        destination_set = irq_destination != 0xff;
    }
    if (destination_set && !msix_unavailable &&
        aether_virtio_pci_msix_prepare(&transport, &transport.msix_device,
                                      irq_destination, AETHER_VIRTIO_BLK_VECTOR)) {
#if AETHER_TEST_VIRTIO_BLK == 4
        msix_unavailable = true;
        return false; /* Simulate rejection after MSI-X preparation. */
#endif
        if (!aether_virtio_pci_queue_vector(&transport, 0, 0)) {
            msix_unavailable = true;
            return false;
        }
    }
    if (transport.msix_cap)
        *(volatile uint16_t *)(uintptr_t)(queue_physical + descriptors) = 0;
    if (!aether_virtio_pci_queue_enable(&transport, 0, queue_size, queue_physical,
            queue_physical + descriptors, queue_physical + used) ||
        !aether_virtio_pci_ready(&transport)) {
        return false;
    }
    last_used = 0;
    ready = modern = true;
    if (transport.msix_cap) {
        if (!aether_virtio_pci_msix_enable(&transport)) {
            msix_unavailable = true;
            ready = false;
            return false;
        }
        irq_active = true;
    }
    return true;
failed:
    aether_virtio_pci_reset(&transport);
    return false;
}

bool aether_virtio_blk_init_next(uint32_t *cursor) {
    if (!cursor) return false;
    if (ready) return true;
    if (quarantined) return false;
    modern = false;
    io_base = 0;
    struct aether_pci_device dev;
    for (uint32_t i = *cursor; i < aether_pci_count(); ++i) {
        *cursor = i + 1u;
        if (!aether_pci_get(i, &dev) || dev.vendor_id != VIRTIO_VENDOR ||
            (dev.device_id != VIRTIO_BLK_LEGACY && dev.device_id != VIRTIO_BLK_MODERN)) continue;
        if (bound && (dev.bus != bound_device.bus || dev.device != bound_device.device ||
                      dev.function != bound_device.function ||
                      dev.vendor_id != bound_device.vendor_id || dev.device_id != bound_device.device_id))
            continue;
        enum aether_virtio_pci_result result = aether_virtio_pci_discover(&dev, &transport);
        if (result == AETHER_VIRTIO_PCI_FOUND) {
            modern = true;
            transport.msix_device = dev;
            if (modern_init()) { bound_device = dev; bound = true; return true; }
            if (stop_device() && msix_unavailable) {
                if (modern_init()) {
#if AETHER_TEST_VIRTIO_BLK == 4
                    extern void aether_blk_test_fallback(void);
                    aether_blk_test_fallback();
#endif
                    bound_device = dev; bound = true; return true;
                }
                (void)stop_device();
            }
            return false;
        }
        if (result == AETHER_VIRTIO_PCI_ABSENT && dev.device_id == VIRTIO_BLK_LEGACY) {
            if (legacy_init(&dev)) { bound_device = dev; bound = true; return true; }
            (void)stop_device();
            return false;
        }
        return false;
    }
    return false;
}
bool aether_virtio_blk_init(void) {
    uint32_t cursor = 0;
    return aether_virtio_blk_init_next(&cursor);
}
bool aether_virtio_blk_discard_probe(void) {
    if (quarantined || !stop_device()) return false;
    bound = false;
    return true;
}

static void notify_queue(void) {
    if (modern) aether_virtio_pci_notify(&transport, 0);
    else outw(io_base + 0x10u, 0);
}

uint64_t aether_virtio_blk_sector_count(void) { return ready ? capacity_sectors : 0; }
bool aether_virtio_blk_modern(void) { return ready && modern; }
bool aether_virtio_blk_high_mmio(void) { return ready && modern && transport.high_mmio; }

/* A failed write may already have reached the disk. The caller must remount
   and recover its journal before issuing further writes. No request is retried. */
bool aether_virtio_blk_recover(void) {
    if (ready || quarantined) return false;
    return aether_virtio_blk_init();
}

/* One request owns the DMA buffer until its used-ring entry is observed.
   Prefetch leaves that request outstanding across the return to user space. */
static bool start_request(uint32_t minimum_length) {
    pending = true;
    pending_ticks = 0;
    pending_length = minimum_length;
    pending_index = last_used;
    notify_queue();
#if AETHER_TEST_VIRTIO_BLK == 2
    if (inject_timeout) {
        inject_timeout = false;
        (void)stop_device();
        return false;
    }
#endif
    return true;
}

static bool collect_request(void) {
    uint16_t current = *used_index();
    if (!pending || (uint16_t)(current - pending_index) != 1u) return false;
    __asm__ volatile("lfence" ::: "memory");
    struct virtq_used_elem result = used_ring()[pending_index % queue_size];
    if (result.id != 0 || result.length < pending_length) return false;
    ++last_used;
    pending = false;
#if AETHER_TEST_STORAGE_WAIT == 2
    if (pending_async) {
        static bool injected;
        if (!injected) {
            injected = true;
            pending_async = false;
            async_done = true;
            async_ok = false;
            return false;
        }
    }
#endif
#if AETHER_TEST_VIRTIO_BLK == 4
    if (pending_prefetch) {
        static bool injected;
        if (!injected) {
            extern void aether_blk_test_prefetch_error(void);
            injected = true;
            pending_prefetch = false;
            aether_blk_test_prefetch_error();
            return false;
        }
    }
#endif
    if (request_status != 0) {
        pending_prefetch = false;
        if (pending_async) {
            pending_async = false;
            async_done = true;
            async_ok = false;
        }
        return false;
    }
    if (pending_async) {
        if (async_read)
            for (size_t i = 0; i < async_bytes; ++i) async_data[i] = request_data[i];
        pending_async = false;
        async_done = async_ok = true;
    }
    if (pending_prefetch) {
        for (size_t i = 0; i < cached_count * 512u; ++i) cache_data[i] = request_data[i];
        cached = true;
        pending_prefetch = false;
    }
    return true;
}

static bool finish_request(void) {
    if (!pending) return ready;
    for (uint32_t spin = 0; spin < VIRTIO_TIMEOUT; ++spin) {
        if (*used_index() != pending_index) {
            if (collect_request()) return true;
            if (!pending) return false; /* Device reported an I/O error. */
            break; /* Invalid used-ring entry. */
        }
    }
    (void)stop_device();
    return false;
}

/* An independently owned request reports its error to its owner. A timeout
   or malformed completion still stops the device. */
static bool drain_request(void) {
    if (!pending) return ready;
    bool independent = pending_prefetch || pending_async;
    return finish_request() || (independent && ready && !pending);
}

static bool valid_range(uint64_t sector, size_t count) {
    return ready && count && count <= 32u && sector < capacity_sectors &&
           count <= capacity_sectors - sector;
}

static bool begin_transfer(uint64_t sector, size_t count, bool write) {
    struct virtq_desc *descs = (struct virtq_desc *)(uintptr_t)queue_physical;
    uint32_t bytes = (uint32_t)count * 512u;
    request_header.type = write ? 1u : 0u;
    request_header.reserved = 0;
    request_header.sector = sector;
    request_status = 0xffu;
    descs[0] = (struct virtq_desc){(uintptr_t)&request_header, sizeof(request_header), DESC_NEXT, 1};
    descs[1] = (struct virtq_desc){(uintptr_t)request_data, bytes,
        (uint16_t)(DESC_NEXT | (write ? 0u : DESC_WRITE)), 2};
    descs[2] = (struct virtq_desc){(uintptr_t)&request_status, 1u, DESC_WRITE, 0};
    uint16_t avail = *avail_index();
    avail_ring()[avail % queue_size] = 0;
    __asm__ volatile("sfence" ::: "memory");
    *avail_index() = (uint16_t)(avail + 1u);
    __asm__ volatile("sfence" ::: "memory");
    return start_request(write ? 1u : bytes + 1u);
}

static bool begin_flush(void) {
    cached = false;
    struct virtq_desc *descs = (struct virtq_desc *)(uintptr_t)queue_physical;
    request_header.type = 4u;
    request_header.reserved = 0;
    request_header.sector = 0;
    request_status = 0xffu;
    descs[0] = (struct virtq_desc){(uintptr_t)&request_header,
        sizeof(request_header), DESC_NEXT, 1};
    descs[1] = (struct virtq_desc){(uintptr_t)&request_status, 1u, DESC_WRITE, 0};
    uint16_t avail = *avail_index();
    avail_ring()[avail % queue_size] = 0;
    __asm__ volatile("sfence" ::: "memory");
    *avail_index() = (uint16_t)(avail + 1u);
    __asm__ volatile("sfence" ::: "memory");
    return start_request(1u);
}

int aether_virtio_blk_async_start(uint64_t owner, uint64_t sector, size_t count) {
    if (!owner || !valid_range(sector, count)) return -1;
    if (async_owner || pending) return 0;
    async_owner = owner;
    async_read = true;
    async_done = async_ok = false;
    async_bytes = count * 512u;
    if (cached && sector == cached_sector && count == cached_count
#if AETHER_TEST_STORAGE_WAIT == 1 || AETHER_TEST_JOURNAL_HOLD != 0
        && false
#endif
        ) {
        for (size_t i = 0; i < async_bytes; ++i) async_data[i] = cache_data[i];
        cached = false;
        async_done = async_ok = true;
#if AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4
        extern void aether_blk_test_cache_hit(void);
        aether_blk_test_cache_hit();
#endif
        return 1;
    }
    if (!begin_transfer(sector, count, false)) {
        async_owner = 0;
        return -1;
    }
    pending_async = true;
#if AETHER_TEST_STORAGE_WAIT == 1
    test_hold_ticks = 25;
#endif
    return 1;
}

/* Writes and flushes use the same owned slot as reads. The input is copied
   into driver-owned DMA memory before the request is published. */
int aether_virtio_blk_async_write(uint64_t owner, uint64_t sector,
                                  const void *data, size_t count) {
    if (!owner || !data || !valid_range(sector, count) || read_only) return -1;
    if (async_owner || pending) return 0;
    async_owner = owner;
    async_read = false;
    async_done = async_ok = false;
    cached = false;
    for (size_t i = 0; i < count * 512u; ++i)
        request_data[i] = ((const uint8_t *)data)[i];
    if (!begin_transfer(sector, count, true)) {
        async_owner = 0;
        return -1;
    }
    pending_async = true;
#if AETHER_TEST_STORAGE_WAIT == 1
    test_hold_ticks = 25;
#endif
    return 1;
}

int aether_virtio_blk_async_flush(uint64_t owner) {
    if (!owner || !aether_virtio_blk_flush_supported()) return -1;
    if (async_owner || pending) return 0;
    async_owner = owner;
    async_read = false;
    async_done = async_ok = false;
    if (!begin_flush()) {
        async_owner = 0;
        return -1;
    }
    pending_async = true;
#if AETHER_TEST_STORAGE_WAIT == 1
    test_hold_ticks = 25;
#endif
    return 1;
}

#if AETHER_TEST_JOURNAL_HOLD != 0
void aether_virtio_blk_test_hold(unsigned ticks) {
    if (pending_async) test_hold_ticks = ticks;
}
#endif

bool aether_virtio_blk_async_reassign(uint64_t owner, uint64_t new_owner) {
    if (!owner || !new_owner || (async_owner && async_owner != owner)) return false;
    if (async_owner == owner) async_owner = new_owner;
    return true;
}

int aether_virtio_blk_async_finish(uint64_t owner) {
    if (!owner || owner != async_owner || async_read) return -1;
    if (!async_done) return 0;
    bool ok = async_ok;
    async_owner = 0;
    async_done = async_ok = false;
    return ok ? 1 : -1;
}

int aether_virtio_blk_async_take(uint64_t owner, size_t offset, void *out, size_t length) {
    if (!owner || owner != async_owner || !async_read || !out || offset > async_bytes ||
        length > async_bytes - offset) return -1;
    if (!async_done) return 0;
    bool ok = async_ok;
    if (ok)
        for (size_t i = 0; i < length; ++i) ((uint8_t *)out)[i] = async_data[offset + i];
    async_owner = 0;
    async_done = async_ok = false;
    return ok ? 1 : -1;
}

bool aether_virtio_blk_async_available(uint64_t owner) {
    return !ready || (async_owner == owner && async_done) ||
           (!async_owner && !pending);
}

void aether_virtio_blk_poll(void) {
#if AETHER_TEST_STORAGE_WAIT == 1 || AETHER_TEST_JOURNAL_HOLD != 0
    if (pending_async && test_hold_ticks) {
        --test_hold_ticks;
        return;
    }
#endif
    if (!ready || !pending) return;
    if (*used_index() == pending_index) {
        /* A speculative read has no waiting task to enforce a deadline. */
        if (pending_prefetch && ++pending_ticks >= 500u && stop_device())
            (void)aether_virtio_blk_recover();
        return;
    }
    if (!collect_request() && pending) (void)stop_device();
}

void aether_virtio_blk_async_cancel(uint64_t owner) {
    if (!owner || owner != async_owner) return;
    aether_virtio_blk_poll();
    /* A device may still own the DMA buffer. Reset before releasing it. */
    if (pending_async && stop_device()) (void)aether_virtio_blk_recover();
    async_owner = 0;
    async_done = async_ok = false;
}

bool aether_virtio_blk_prefetch(uint64_t sector, size_t count) {
    if (!valid_range(sector, count) || pending) return false;
    if (cached && cached_sector == sector && cached_count == count) return true;
    cached = false;
    if (!begin_transfer(sector, count, false)) return false;
    pending_prefetch = true;
    cached_sector = sector;
    cached_count = count;
    return true;
}

bool aether_virtio_blk_handle_irq(void) {
    if (!ready || !irq_active || !pending || *used_index() == pending_index) return false;
#if AETHER_TEST_STORAGE_WAIT == 1 || AETHER_TEST_JOURNAL_HOLD != 0
    if (pending_async && test_hold_ticks) return false;
#endif
    if (!collect_request() && pending) (void)stop_device();
    return true;
}

static bool transfer(uint64_t sector, void *data, size_t count, bool write) {
    if (!valid_range(sector, count) || !data || (write && read_only)) return false;
    if (pending && !drain_request()) return false;
    uint32_t bytes = (uint32_t)count * 512u;
    if (cached && !write && sector == cached_sector && count == cached_count) {
        cached = false;
#if AETHER_TEST_VIRTIO_BLK == 3 || AETHER_TEST_VIRTIO_BLK == 4
        extern void aether_blk_test_cache_hit(void);
        aether_blk_test_cache_hit();
#endif
        for (uint32_t i = 0; i < bytes; ++i) ((uint8_t *)data)[i] = cache_data[i];
        return true;
    }
    if (write) cached = false;
    if (write)
        for (uint32_t i = 0; i < bytes; ++i) request_data[i] = ((const uint8_t *)data)[i];
    if (!begin_transfer(sector, count, write) || !finish_request()) return false;
    if (!write)
        for (uint32_t i = 0; i < bytes; ++i) ((uint8_t *)data)[i] = request_data[i];
    return true;
}

bool aether_virtio_blk_read_sectors(uint64_t sector, void *buffer, size_t count) {
    return transfer(sector, buffer, count, false);
}
bool aether_virtio_blk_write_sectors(uint64_t sector, const void *buffer, size_t count) {
    return transfer(sector, (void *)buffer, count, true);
}
bool aether_virtio_blk_read_sector(uint64_t sector, void *buffer) {
    return aether_virtio_blk_read_sectors(sector, buffer, 1);
}
bool aether_virtio_blk_write_sector(uint64_t sector, const void *buffer) {
    return aether_virtio_blk_write_sectors(sector, buffer, 1);
}

bool aether_virtio_blk_flush_supported(void) {
    return ready && flush_supported && !read_only;
}

bool aether_virtio_blk_flush(void) {
    if (!ready || !flush_supported || read_only) return false;
    if (pending && !drain_request()) return false;
    return begin_flush() && finish_request();
}

#if AETHER_TEST_VIRTIO_BLK == 2
bool aether_virtio_blk_recovery_test(void) {
    uint8_t data[512];
    if (!aether_virtio_blk_read_sector(7, data)) return false;
    inject_timeout = true;
    if (aether_virtio_blk_read_sector(7, data) || ready ||
        !aether_virtio_blk_recover() || !aether_virtio_blk_read_sector(7, data))
        return false;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i ^ 0xa5u)) return false;
    uint64_t retained_queue = queue_physical;
    inject_timeout = inject_reset_failure = true;
    return !aether_virtio_blk_read_sector(7, data) && !ready && quarantined &&
           queue_physical == retained_queue && retained_queue &&
           !aether_virtio_blk_recover() && !aether_virtio_blk_init();
}
#endif

bool aether_virtio_blk_test(void) {
    static uint8_t expected[32u * 512u];
    static uint8_t output[32u * 512u];
    if (!ready || capacity_sectors < 96 || !aether_virtio_blk_read_sector(7, output) ||
        aether_virtio_blk_read_sectors(64, output, 0) ||
        aether_virtio_blk_read_sectors(64, output, 33)) return false;
    for (uint32_t i = 0; i < 512; ++i) {
        if (output[i] != (uint8_t)(i ^ 0xa5u)) return false;
    }
    if (!aether_virtio_blk_read_sectors(64, output, 32)) return false;
    for (uint32_t i = 0; i < sizeof(output); ++i)
        if (output[i]) return false;
    for (uint32_t i = 0; i < sizeof(expected); ++i)
        expected[i] = (uint8_t)(i * 3u + (i / 512u) * 29u + 7u);
    if (!aether_virtio_blk_write_sectors(64, expected, 32) ||
        (flush_supported && !aether_virtio_blk_flush()) ||
        !aether_virtio_blk_read_sectors(64, output, 32)) return false;
    for (uint32_t i = 0; i < sizeof(expected); ++i)
        if (expected[i] != output[i]) return false;
    return true;
}
