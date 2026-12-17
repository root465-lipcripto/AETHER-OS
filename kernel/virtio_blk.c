#include "virtio_blk.h"

#include "memory.h"
#include "pci.h"
#include "virtio_pci.h"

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
static struct aether_virtio_pci transport;
static struct virtio_blk_header request_header __attribute__((aligned(16)));
static volatile uint8_t request_status __attribute__((aligned(16)));
/* The device never receives a pointer into a caller's stack or buffer. */
static uint8_t request_data[512] __attribute__((aligned(16)));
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
    if (!aether_virtio_pci_queue_enable(&transport, 0, queue_size, queue_physical,
            queue_physical + descriptors, queue_physical + used) ||
        !aether_virtio_pci_ready(&transport)) {
        return false;
    }
    last_used = 0;
    ready = modern = true;
    return true;
failed:
    aether_virtio_pci_reset(&transport);
    return false;
}

bool aether_virtio_blk_init(void) {
    if (ready) return true;
    if (quarantined) return false;
    modern = false;
    io_base = 0;
    struct aether_pci_device dev;
    for (uint32_t i = 0; i < aether_pci_count(); ++i) {
        if (!aether_pci_get(i, &dev) || dev.vendor_id != VIRTIO_VENDOR ||
            (dev.device_id != VIRTIO_BLK_LEGACY && dev.device_id != VIRTIO_BLK_MODERN)) continue;
        enum aether_virtio_pci_result result = aether_virtio_pci_discover(&dev, &transport);
        if (result == AETHER_VIRTIO_PCI_FOUND) {
            modern = true;
            if (modern_init()) return true;
            (void)stop_device();
            return false;
        }
        if (result == AETHER_VIRTIO_PCI_ABSENT && dev.device_id == VIRTIO_BLK_LEGACY) {
            if (legacy_init(&dev)) return true;
            (void)stop_device();
            return false;
        }
        return false;
    }
    return false;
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

static bool submit(uint32_t minimum_length) {
    uint16_t before = last_used;
    notify_queue();
#if AETHER_TEST_VIRTIO_BLK == 2
    if (inject_timeout) {
        inject_timeout = false;
        (void)stop_device();
        return false;
    }
#endif
    for (uint32_t spin = 0; spin < VIRTIO_TIMEOUT; ++spin) {
        uint16_t current = *used_index();
        if (current != before) {
            if ((uint16_t)(current - before) != 1u) break;
            __asm__ volatile("lfence" ::: "memory");
            volatile struct virtq_used_elem *used = used_ring();
            struct virtq_used_elem result = used[before % queue_size];
            if (result.id != 0 || result.length < minimum_length) break;
            ++last_used;
            return true;
        }
    }
    (void)stop_device();
    return false;
}

static bool transfer(uint64_t sector, void *data, bool write) {
    if (!ready || !data || sector >= capacity_sectors || (write && read_only))
        return false;
    struct virtq_desc *descs = (struct virtq_desc *)(uintptr_t)queue_physical;
    request_header.type = write ? 1u : 0u;
    request_header.reserved = 0;
    request_header.sector = sector;
    request_status = 0xffu;
    descs[0] = (struct virtq_desc){(uintptr_t)&request_header, sizeof(request_header), DESC_NEXT, 1};
    if (write)
        for (unsigned i = 0; i < 512u; ++i) request_data[i] = ((const uint8_t *)data)[i];
    descs[1] = (struct virtq_desc){(uintptr_t)request_data, 512u,
        (uint16_t)(DESC_NEXT | (write ? 0u : DESC_WRITE)), 2};
    descs[2] = (struct virtq_desc){(uintptr_t)&request_status, 1u, DESC_WRITE, 0};
    uint16_t avail = *avail_index();
    avail_ring()[avail % queue_size] = 0;
    __asm__ volatile("sfence" ::: "memory");
    *avail_index() = (uint16_t)(avail + 1u);
    __asm__ volatile("sfence" ::: "memory");
    if (!submit(write ? 1u : 513u) || request_status != 0) return false;
    if (!write)
        for (unsigned i = 0; i < 512u; ++i) ((uint8_t *)data)[i] = request_data[i];
    return true;
}

bool aether_virtio_blk_read_sector(uint64_t sector, void *buffer) {
    return transfer(sector, buffer, false);
}
bool aether_virtio_blk_write_sector(uint64_t sector, const void *buffer) {
    return transfer(sector, (void *)buffer, true);
}

bool aether_virtio_blk_flush_supported(void) {
    return ready && flush_supported && !read_only;
}

bool aether_virtio_blk_flush(void) {
    if (!ready || !flush_supported || read_only) return false;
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
    return submit(1) && request_status == 0;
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
    uint8_t expected[512];
    uint8_t output[512];
    if (!ready || capacity_sectors < 9 || !aether_virtio_blk_read_sector(7, output)) return false;
    for (uint32_t i = 0; i < 512; ++i) {
        expected[i] = (uint8_t)(i ^ 0xa5u);
        if (output[i] != expected[i]) return false;
    }
    for (uint32_t i = 0; i < 512; ++i) expected[i] = (uint8_t)(i * 3u + 7u);
    if (!aether_virtio_blk_write_sector(8, expected) ||
        (flush_supported && !aether_virtio_blk_flush()) ||
        !aether_virtio_blk_read_sector(8, output)) return false;
    for (uint32_t i = 0; i < 512; ++i)
        if (expected[i] != output[i]) return false;
    return true;
}
