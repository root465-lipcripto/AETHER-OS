#include "virtio_net.h"

#include "memory.h"
#include "net_packet.h"
#include "pci.h"
#include "virtio_pci.h"
#include "lapic.h"

#define VIRTIO_VENDOR 0x1af4u
#define VIRTIO_NET_LEGACY 0x1000u
#define VIRTIO_NET_MODERN 0x1041u
#define VIRTQ_ALIGN 4096u
#define VIRTIO_TIMEOUT 100000000u
#define VIRTIO_NET_QUEUE_SIZE 256u
#define VIRTIO_NET_HEADER_SIZE 12u
#define VIRTIO_NET_BUFFER_SIZE (VIRTIO_NET_HEADER_SIZE + AETHER_NET_MAX_FRAME_SIZE)
#define DESC_WRITE 2u
#define STATUS_ACK 1u
#define STATUS_DRIVER 2u
#define STATUS_DRIVER_OK 4u
#define VIRTIO_NET_F_MAC (1u << 5)

struct virtq_desc { uint64_t address; uint32_t length; uint16_t flags; uint16_t next; };
struct virtq_used_elem { uint32_t id; uint32_t length; };
_Static_assert(sizeof(struct virtq_desc) == 16, "VirtIO descriptor layout");

static uint16_t io_base;
static uint16_t rx_queue_size;
static uint16_t tx_queue_size;
static uint64_t rx_queue_physical;
static uint64_t tx_queue_physical;
static uint16_t rx_last_used;
static uint16_t rx_available;
static uint16_t tx_last_used;
static uint16_t tx_available;
static bool ready, modern;
static bool quarantined, faulted;
static bool irq_active, destination_set, msix_unavailable;
static uint8_t irq_destination;
#if AETHER_TEST_VIRTIO_NET >= 2
static bool inject_timeout, inject_reset_failure;
#endif
static unsigned header_size;
static struct aether_virtio_pci transport;
static uint8_t device_mac[6];
static uint8_t rx_buffers[VIRTIO_NET_QUEUE_SIZE][VIRTIO_NET_BUFFER_SIZE]
    __attribute__((aligned(16)));
static uint8_t tx_buffer[VIRTIO_NET_BUFFER_SIZE] __attribute__((aligned(16)));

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

static uint64_t used_offset(uint16_t size) {
    uint64_t bytes = (uint64_t)size * sizeof(struct virtq_desc) + 6u +
                     (uint64_t)size * sizeof(uint16_t);
    return (bytes + VIRTQ_ALIGN - 1u) & ~(uint64_t)(VIRTQ_ALIGN - 1u);
}

static uint32_t queue_pages(uint16_t size) {
    uint64_t end = used_offset(size) + 6u +
                   (uint64_t)size * sizeof(struct virtq_used_elem);
    return (uint32_t)((end + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
}

static volatile uint16_t *queue_available_index(uint64_t physical,
                                                 uint16_t size) {
    return (volatile uint16_t *)(uintptr_t)(physical +
        (uint64_t)size * sizeof(struct virtq_desc) + 2u);
}

static volatile uint16_t *queue_available_ring(uint64_t physical,
                                                uint16_t size) {
    return (volatile uint16_t *)(uintptr_t)(physical +
        (uint64_t)size * sizeof(struct virtq_desc) + 4u);
}

static volatile uint16_t *queue_used_index(uint64_t physical, uint16_t size) {
    return (volatile uint16_t *)(uintptr_t)(physical + used_offset(size) + 2u);
}

static volatile struct virtq_used_elem *queue_used_ring(uint64_t physical,
                                                         uint16_t size) {
    return (volatile struct virtq_used_elem *)((uintptr_t)
        queue_used_index(physical, size) + 2u);
}

static bool find_device(struct aether_pci_device *device_out) {
    for (uint32_t i = 0; i < aether_pci_count(); ++i) {
        struct aether_pci_device device;
        if (aether_pci_get(i, &device) && device.vendor_id == VIRTIO_VENDOR &&
            (device.device_id == VIRTIO_NET_LEGACY || device.device_id == VIRTIO_NET_MODERN)) {
            *device_out = device;
            return true;
        }
    }
    return false;
}

static bool configure_queue(uint16_t index, uint64_t *physical_out,
                            uint16_t *size_out) {
    uint16_t size;
    if (modern) {
        size = aether_virtio_pci_queue_size(&transport, index);
        if (size > VIRTIO_NET_QUEUE_SIZE) size = VIRTIO_NET_QUEUE_SIZE;
    } else {
        outw(io_base + 0x0eu, index);
        size = inw(io_base + 0x0cu);
    }
    if (size < 2u || size > VIRTIO_NET_QUEUE_SIZE ||
        (size & (size - 1u)) != 0) return false;
    uint32_t pages = queue_pages(size);
    uint64_t physical = aether_page_alloc_contiguous(pages);
    if (!physical) return false;
    *physical_out = physical;
    *size_out = size;
    if (physical / VIRTQ_ALIGN > UINT32_MAX) return false;
    for (uint32_t i = 0; i < pages; ++i)
        for (uint32_t b = 0; b < AETHER_PAGE_SIZE; ++b)
            ((volatile uint8_t *)(uintptr_t)physical)[i * AETHER_PAGE_SIZE + b] = 0;
    /* Polling driver. Suppress used-buffer interrupts where supported. */
    *(volatile uint16_t *)(uintptr_t)(physical + (uint64_t)size * 16u) = 1u;
    if (modern) {
        uint64_t descriptors = (uint64_t)size * sizeof(struct virtq_desc);
#if AETHER_TEST_VIRTIO_NET == 4
        if (index == 0 && transport.msix_cap) {
            msix_unavailable = true;
            return false;
        }
#endif
        if (index == 0 && transport.msix_cap &&
            !aether_virtio_pci_queue_vector(&transport, index, 0)) {
            msix_unavailable = true;
            return false;
        }
        if (!aether_virtio_pci_queue_enable(&transport, index, size, physical,
                physical + descriptors, physical + used_offset(size))) return false;
    } else {
        outl(io_base + 0x08u, (uint32_t)(physical / VIRTQ_ALIGN));
        if (inl(io_base + 0x08u) != (uint32_t)(physical / VIRTQ_ALIGN)) return false;
    }
    return true;
}

static void release_queues(void) {
    const uint64_t physical[2] = {rx_queue_physical, tx_queue_physical};
    const uint16_t size[2] = {rx_queue_size, tx_queue_size};
    for (unsigned q = 0; q < 2; ++q)
        if (physical[q] && size[q])
            for (uint32_t i = 0; i < queue_pages(size[q]); ++i)
                (void)aether_page_free(physical[q] + (uint64_t)i * AETHER_PAGE_SIZE);
    rx_queue_physical = tx_queue_physical = 0;
    rx_queue_size = tx_queue_size = 0;
}

/* Stop DMA before releasing queues or reusing the static packet buffers. */
static void stop_device(void) {
    ready = false;
    irq_active = false;
    if (modern) aether_virtio_pci_msix_mask(&transport);
    bool stopped = false;
#if AETHER_TEST_VIRTIO_NET >= 2
    if (inject_reset_failure) {
        quarantined = true;
        faulted = false;
        return;
    }
#endif
    if (modern) stopped = aether_virtio_pci_reset(&transport);
    else if (io_base) {
        outb(io_base + 0x12u, 0);
        for (unsigned i = 0; i < VIRTIO_TIMEOUT && inb(io_base + 0x12u); ++i) { }
        stopped = inb(io_base + 0x12u) == 0;
    }
    if (!stopped) {
        quarantined = true;
        faulted = false;
        return;
    }
    if (modern) aether_virtio_pci_msix_disable(&transport);
    release_queues();
    faulted = true;
}

static bool read_mac_consistent(void) {
    uint8_t first[6], second[6];
    for (uint32_t attempt = 0; attempt < 8u; ++attempt) {
        for (uint32_t i = 0; i < 6u; ++i) first[i] = inb(io_base + 0x14u + i);
        for (uint32_t i = 0; i < 6u; ++i) second[i] = inb(io_base + 0x14u + i);
        bool same = true;
        for (uint32_t i = 0; i < 6u; ++i)
            if (first[i] != second[i]) same = false;
        if (same) {
            for (uint32_t i = 0; i < 6u; ++i) device_mac[i] = first[i];
            return (device_mac[0] & 1u) == 0 &&
                   (device_mac[0] | device_mac[1] | device_mac[2] |
                    device_mac[3] | device_mac[4] | device_mac[5]) != 0;
        }
    }
    return false;
}

bool aether_virtio_net_init(void) {
    if (ready) return true;
    if (quarantined) return false;
    ready = false;
    faulted = false;
    io_base = 0;
    rx_queue_size = tx_queue_size = 0;
    rx_last_used = rx_available = tx_last_used = tx_available = 0;
    struct aether_pci_device device;
    uint32_t bar, command_status;
    if (!find_device(&device)) return false;
    enum aether_virtio_pci_result found = aether_virtio_pci_discover(&device, &transport);
    modern = found == AETHER_VIRTIO_PCI_FOUND;
    header_size = modern ? 12u : 10u;
    if (modern) {
        uint32_t features;
        if (!aether_virtio_pci_begin(&transport, VIRTIO_NET_F_MAC, &features) ||
            !(features & VIRTIO_NET_F_MAC) ||
            !aether_virtio_pci_config_bytes(&transport, device_mac, 6)) goto failed;
        uint8_t any = 0;
        for (unsigned i = 0; i < 6; ++i) any |= device_mac[i];
        if (!any || (device_mac[0] & 1u)) goto failed;
        if (!destination_set && aether_lapic_timer_active()) {
            irq_destination = aether_lapic_id();
            destination_set = irq_destination != 0xff;
        }
        if (destination_set && !msix_unavailable)
            (void)aether_virtio_pci_msix_prepare(&transport, &device,
                irq_destination, AETHER_VIRTIO_NET_VECTOR);
    } else {
        if (found != AETHER_VIRTIO_PCI_ABSENT || device.device_id != VIRTIO_NET_LEGACY ||
            !aether_pci_read_config32(&device, 0x10u, &bar) || (bar & 1u) == 0 ||
            !aether_pci_read_config32(&device, 0x04u, &command_status)) return false;
        io_base = (uint16_t)(bar & 0xfffcu);
        if (io_base == 0 || io_base > 0xff00u ||
            !aether_pci_write_config16(&device, 0x04u,
                (uint16_t)command_status | 0x0005u)) return false;
        outb(io_base + 0x12u, 0);
        for (uint32_t spin = 0; spin < VIRTIO_TIMEOUT && inb(io_base + 0x12u) != 0;
             ++spin) { }
        if (inb(io_base + 0x12u) != 0) goto failed;
        outb(io_base + 0x12u, STATUS_ACK | STATUS_DRIVER);
        uint32_t features = inl(io_base);
        if ((features & VIRTIO_NET_F_MAC) == 0) goto failed;
        outl(io_base + 0x04u, VIRTIO_NET_F_MAC);
        if (!read_mac_consistent()) goto failed;
    }
    if (!configure_queue(0, &rx_queue_physical, &rx_queue_size) ||
        !configure_queue(1, &tx_queue_physical, &tx_queue_size)) {
        if (msix_unavailable && transport.msix_cap && modern) goto msix_failed;
        goto failed;
    }
    if (transport.msix_cap && modern) {
        /* Enable used-buffer notifications on RX. TX remains synchronous. */
        *(volatile uint16_t *)(uintptr_t)(rx_queue_physical +
            (uint64_t)rx_queue_size * sizeof(struct virtq_desc)) = 0;
    }

    struct virtq_desc *rx_descs = (struct virtq_desc *)(uintptr_t)rx_queue_physical;
    volatile uint16_t *rx_ring = queue_available_ring(rx_queue_physical,
                                                      rx_queue_size);
    for (uint16_t i = 0; i < rx_queue_size; ++i) {
        rx_descs[i].address = (uintptr_t)rx_buffers[i];
        rx_descs[i].length = header_size + AETHER_NET_MAX_FRAME_SIZE;
        rx_descs[i].flags = DESC_WRITE;
        rx_descs[i].next = 0;
        rx_ring[i] = i;
    }
    __asm__ volatile("" ::: "memory");
    *queue_available_index(rx_queue_physical, rx_queue_size) = rx_queue_size;
    if (modern) {
        if (!aether_virtio_pci_ready(&transport)) goto failed;
    } else {
        outb(io_base + 0x12u, STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK);
        if ((inb(io_base + 0x12u) & (STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK)) !=
            (STATUS_ACK | STATUS_DRIVER | STATUS_DRIVER_OK)) goto failed;
    }
    ready = true;
    if (modern && transport.msix_cap) {
        if (!aether_virtio_pci_msix_enable(&transport)) goto msix_failed;
        irq_active = true;
    }
    if (modern) aether_virtio_pci_notify(&transport, 0);
    else outw(io_base + 0x10u, 0);
    return true;
failed:
    stop_device();
    return false;
msix_failed:
    /* A device may reject vector assignment. Reset before retrying without
       MSI-X so the queue and feature state are clean. */
    msix_unavailable = true;
    stop_device();
    return !quarantined && aether_virtio_net_init();
}

bool aether_virtio_net_ready(void) { return ready; }
bool aether_virtio_net_irq_active(void) { return ready && irq_active; }
#if AETHER_TEST_VIRTIO_NET == 4
bool aether_virtio_net_msix_rejected_test(void) {
    return ready && msix_unavailable && !irq_active;
}
#endif
bool aether_virtio_net_rx_pending(void) {
    return ready && rx_queue_physical &&
        *queue_used_index(rx_queue_physical, rx_queue_size) != rx_last_used;
}
bool aether_virtio_net_handle_irq(void) {
    return aether_virtio_net_irq_active() && aether_virtio_net_rx_pending();
}

bool aether_virtio_net_recover(void) {
    if (!faulted || quarantined || ready) return false;
    bool recovered = aether_virtio_net_init();
    if (!recovered) faulted = false;
    return recovered;
}

bool aether_virtio_net_mac(uint8_t mac_out[6]) {
    if (!ready || !mac_out) return false;
    for (uint32_t i = 0; i < 6u; ++i) mac_out[i] = device_mac[i];
    return true;
}

bool aether_virtio_net_transmit(const void *frame, size_t frame_length) {
    if (!ready || !frame || frame_length < AETHER_ETHERNET_HEADER_SIZE ||
        frame_length > AETHER_NET_MAX_FRAME_SIZE) return false;
    volatile uint16_t *used_index = queue_used_index(tx_queue_physical,
                                                    tx_queue_size);
    if (*used_index != tx_last_used) {
        stop_device();
        return false;
    }

    for (uint32_t i = 0; i < header_size; ++i) tx_buffer[i] = 0;
    const uint8_t *input = frame;
    for (size_t i = 0; i < frame_length; ++i)
        tx_buffer[header_size + i] = input[i];
    struct virtq_desc *descs = (struct virtq_desc *)(uintptr_t)tx_queue_physical;
    descs[0].address = (uintptr_t)tx_buffer;
    descs[0].length = (uint32_t)(header_size + frame_length);
    descs[0].flags = 0;
    descs[0].next = 0;
    volatile uint16_t *available = queue_available_ring(tx_queue_physical,
                                                        tx_queue_size);
    available[tx_available % tx_queue_size] = 0;
    ++tx_available;
    __asm__ volatile("" ::: "memory");
    *queue_available_index(tx_queue_physical, tx_queue_size) = tx_available;
    if (modern) aether_virtio_pci_notify(&transport, 1);
    else outw(io_base + 0x10u, 1);
#if AETHER_TEST_VIRTIO_NET >= 2
    if (inject_timeout) {
        inject_timeout = false;
        stop_device();
        return false;
    }
#endif
    for (uint32_t spin = 0; spin < VIRTIO_TIMEOUT; ++spin) {
        if (*used_index != tx_last_used) {
            if ((uint16_t)(*used_index - tx_last_used) != 1u) {
                stop_device();
                return false;
            }
            volatile struct virtq_used_elem *used = queue_used_ring(
                tx_queue_physical, tx_queue_size);
            if (used[tx_last_used % tx_queue_size].id != 0) {
                stop_device();
                return false;
            }
            ++tx_last_used;
            return true;
        }
    }
    stop_device();
    return false;
}

bool aether_virtio_net_receive(void *frame_out, size_t frame_capacity,
                               size_t *frame_length_out) {
    if (!ready || !frame_out || !frame_length_out || frame_capacity == 0)
        return false;
    volatile uint16_t *used_index = queue_used_index(rx_queue_physical,
                                                    rx_queue_size);
    while (rx_last_used != *used_index) {
        volatile struct virtq_used_elem *used = queue_used_ring(rx_queue_physical,
                                                                rx_queue_size);
        if ((uint16_t)(*used_index - rx_last_used) > rx_queue_size) {
            stop_device();
            return false;
        }
        struct virtq_used_elem completed = used[rx_last_used % rx_queue_size];
        ++rx_last_used;
        if (completed.id >= rx_queue_size || completed.length > VIRTIO_NET_BUFFER_SIZE) {
            stop_device();
            return false;
        }
        uint16_t id = (uint16_t)completed.id;
        bool valid = completed.length >= header_size;
        for (uint32_t i = 0; i < 10u && valid; ++i)
            if (rx_buffers[id][i] != 0) valid = false;
        /* Without MRG_RXBUF this descriptor holds the whole packet. The
           num_buffers field is not used to walk the ring. */
        size_t frame_length = valid ? completed.length - header_size : 0;
        if (frame_length == 0 || frame_length > frame_capacity) valid = false;
        if (valid) {
            for (size_t i = 0; i < frame_length; ++i)
                ((uint8_t *)frame_out)[i] = rx_buffers[id][header_size + i];
            *frame_length_out = frame_length;
        }

        struct virtq_desc *descs = (struct virtq_desc *)(uintptr_t)rx_queue_physical;
        descs[id].address = (uintptr_t)rx_buffers[id];
        descs[id].length = header_size + AETHER_NET_MAX_FRAME_SIZE;
        descs[id].flags = DESC_WRITE;
        descs[id].next = 0;
        volatile uint16_t *available = queue_available_ring(rx_queue_physical,
                                                            rx_queue_size);
        available[rx_available % rx_queue_size] = id;
        ++rx_available;
        __asm__ volatile("" ::: "memory");
        *queue_available_index(rx_queue_physical, rx_queue_size) = rx_available;
        if (modern) aether_virtio_pci_notify(&transport, 0);
        else outw(io_base + 0x10u, 0);
        if (valid) return true;
    }
    return false;
}

#if AETHER_TEST_VIRTIO_NET >= 2
bool aether_virtio_net_recovery_test(void) {
    uint8_t frame[60] = {0};
    for (unsigned i = 0; i < 6; ++i) frame[i] = 0xff;
    for (unsigned i = 0; i < 6; ++i) frame[6 + i] = device_mac[i];
    frame[12] = 0x88;
    frame[13] = 0xb5;
    inject_timeout = true;
    if (aether_virtio_net_transmit(frame, sizeof(frame)) || ready ||
        !aether_virtio_net_recover()) return false;
    if (!aether_virtio_net_transmit(frame, sizeof(frame))) return false;
#if AETHER_TEST_VIRTIO_NET == 3
    return true;
#else
    uint64_t retained_rx = rx_queue_physical, retained_tx = tx_queue_physical;
    inject_timeout = inject_reset_failure = true;
    return !aether_virtio_net_transmit(frame, sizeof(frame)) && !ready && quarantined &&
           retained_rx && retained_tx && rx_queue_physical == retained_rx &&
           tx_queue_physical == retained_tx && !aether_virtio_net_recover() &&
           !aether_virtio_net_init();
#endif
}
#endif

bool aether_virtio_net_test(void) {
    uint8_t tx_frame[] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0, 0, 0,
        0x88, 0xb5, 'A', 'E', 'T', 'H', 'E', 'R', '-', 'T', 'X',
    };
    for (uint32_t i = 0; i < 6u; ++i) tx_frame[6u + i] = device_mac[i];
    if (!aether_virtio_net_transmit(tx_frame, sizeof(tx_frame))) return false;
    uint8_t frame[AETHER_NET_MAX_FRAME_SIZE];
    size_t length = 0;
    bool ipv4_received = false;
    for (uint32_t spin = 0; spin < 1000000000u; ++spin) {
        if (!aether_virtio_net_receive(frame, sizeof(frame), &length)) continue;
        struct aether_ethernet_frame ethernet;
        struct aether_ipv4_packet ipv4;
        if (length < 14u ||
            !aether_ethernet_parse(frame, length, &ethernet) ||
            !aether_ipv4_parse(&ethernet, &ipv4) || ipv4.protocol != 17u ||
            ipv4.payload_length != 9u || ipv4.payload[0] != 'A' ||
            ipv4.payload[1] != 'E' || ipv4.payload[2] != 'T' ||
            ipv4.payload[3] != 'H' || ipv4.payload[4] != 'E' ||
            ipv4.payload[5] != 'R' || ipv4.payload[6] != '-' ||
            ipv4.payload[7] != 'R' || ipv4.payload[8] != 'X') continue;
        ipv4_received = true;
        break;
    }
    if (!ipv4_received) return false;
    for (uint32_t spin = 0; spin < 1000000000u; ++spin) {
        if (!aether_virtio_net_receive(frame, sizeof(frame), &length)) continue;
        struct aether_ethernet_frame ethernet;
        struct aether_ipv6_packet ipv6;
        if (!aether_ethernet_parse(frame, length, &ethernet) ||
            !aether_ipv6_parse(&ethernet, &ipv6) || !ipv6.upper_layer_available ||
            ipv6.next_header != 253u || ipv6.extension_count != 1u ||
            ipv6.payload_length != 10u) continue;
        static const uint8_t expected[] = "AETHER6-RX";
        bool matches = true;
        for (uint32_t i = 0; i < 10u; ++i)
            if (ipv6.payload[i] != expected[i]) matches = false;
        if (matches) return true;
    }
    return false;
}
