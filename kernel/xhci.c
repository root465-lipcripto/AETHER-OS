#include "xhci.h"
#include "memory.h"
#include "vm.h"

#define PCI_CLASS_SERIAL_BUS 0x0cu
#define PCI_SUBCLASS_USB 0x03u
#define PCI_USB_XHCI 0x30u
#define XHCI_PAGE_SIZE 4096u
#define XHCI_RING_TRBS 256u
#define XHCI_MAX_OWNED_PAGES 1030u
#define XHCI_USBSTS_HCHALTED (1u << 0)
#define XHCI_USBSTS_CNR (1u << 11)
#define XHCI_USBCMD_RUN (1u << 0)
#define XHCI_USBCMD_RESET (1u << 1)
#define XHCI_TRB_LINK 6u
#define XHCI_TRB_EVENT_CYCLE (1u << 0)
#define XHCI_TRB_ENABLE_SLOT 9u
#define XHCI_TRB_DISABLE_SLOT 10u
#define XHCI_TRB_ADDRESS_DEVICE 11u
#define XHCI_TRB_CONFIGURE_ENDPOINT 12u
#define XHCI_TRB_SETUP_STAGE 2u
#define XHCI_TRB_DATA_STAGE 3u
#define XHCI_TRB_STATUS_STAGE 4u
#define XHCI_TRB_TRANSFER_EVENT 32u
#define XHCI_TRB_COMMAND_COMPLETION_EVENT 33u
#define XHCI_PENDING_EVENTS 512u
#define XHCI_SLOT_COUNT 256u
#define XHCI_PORTSC_CONNECTED (1u << 0)
#define XHCI_PORTSC_ENABLED (1u << 1)
#define XHCI_PORTSC_RESET (1u << 4)
#define XHCI_PORTSC_SPEED_MASK (0x0fu << 10)
#define XHCI_PORTSC_RESET_CHANGE (1u << 21)
#define XHCI_PORTSC_CHANGE_MASK (0x7fu << 17)
#define XHCI_PORTSC_POWER (1u << 9)
#define XHCI_PORTSC_WAKE_MASK (7u << 25)
#define XHCI_TRB_TYPE_SHIFT 10u
#define XHCI_TRB_SLOT_SHIFT 24u
#define XHCI_TRB_CHAIN (1u << 4)
#define XHCI_TRB_IOC (1u << 5)
#define XHCI_TRB_IDT (1u << 6)
#define XHCI_TRB_DIRECTION_IN (1u << 16)

struct xhci_trb {
    uint64_t parameter;
    uint32_t status;
    uint32_t control;
};

struct xhci_erst_entry {
    uint64_t base;
    uint32_t size;
    uint32_t reserved;
};

_Static_assert(sizeof(struct xhci_trb) == 16u, "xHCI TRB size");
_Static_assert(sizeof(struct xhci_erst_entry) == 16u, "xHCI ERST entry size");

enum xhci_enumeration_state {
    XHCI_ENUMERATION_IDLE,
    XHCI_ENUMERATION_DEVICE_DESCRIPTOR_POST,
    XHCI_ENUMERATION_DEVICE_DESCRIPTOR_WAIT,
    XHCI_ENUMERATION_CONFIG_DESCRIPTOR_POST,
    XHCI_ENUMERATION_CONFIG_DESCRIPTOR_WAIT,
    XHCI_ENUMERATION_CONFIGURE_ENDPOINT_POST,
    XHCI_ENUMERATION_CONFIGURE_ENDPOINT_WAIT,
    XHCI_ENUMERATION_SET_CONFIGURATION_POST,
    XHCI_ENUMERATION_SET_CONFIGURATION_WAIT,
    XHCI_ENUMERATION_SET_PROTOCOL_POST,
    XHCI_ENUMERATION_SET_PROTOCOL_WAIT
};

struct xhci_device_slot {
    bool active, connected;
    bool disable_pending, disable_completed, disable_failed;
    bool disable_failure_reported;
    bool cleanup_needed, address_pending, address_reported;
    uint64_t address_trb, enumeration_trb;
    enum xhci_enumeration_state enumeration;
    uint16_t enumeration_length;
    uint64_t disable_trb;
    uint8_t slot_id, port, speed;
    uint16_t ep0_max_packet;
    uint16_t vendor_id, product_id;
    uint64_t output_context, input_context, ep0_ring, descriptor_buffer;
    uint64_t hid_ring, hid_report;
    uint16_t ep0_enqueue;
    uint8_t ep0_cycle;
    uint16_t hid_enqueue;
    uint16_t hid_wait_index;
    uint8_t hid_cycle;
    bool hid_transfer_pending;
    uint32_t hid_completion_count;
    uint8_t hid_last_completion;
    struct aether_xhci_hid_interface hid;
};

struct xhci_hotplug_port {
    bool reset_pending, reset_reported, enable_needed, enable_pending;
    uint64_t enable_trb;
    uint8_t speed;
};

static struct {
    bool ready, quarantined, dma_configured, interrupts_active;
    uintptr_t bar;
    uint32_t operational_offset;
    uint32_t runtime_offset, doorbell_offset, ports_offset;
    uint8_t max_slots, max_ports, context_size;
    uint64_t pages[XHCI_MAX_OWNED_PAGES];
    uint32_t page_count;
    uint64_t dcbaa, command_ring, event_ring, erst, scratchpad_array;
    uint16_t event_dequeue, command_enqueue;
    struct aether_pci_device pci_device;
    uint8_t event_cycle, command_cycle, command_link_cycle;
    struct xhci_device_slot devices[XHCI_SLOT_COUNT];
    struct aether_xhci_event pending[XHCI_PENDING_EVENTS];
    uint16_t pending_head, pending_count;
    uint8_t last_transfer_code;
    uint8_t last_hid_completion;
    bool occupied_ports[XHCI_SLOT_COUNT];
    struct xhci_hotplug_port hotplug_ports[XHCI_SLOT_COUNT];
} controller;

static uint32_t get32(const uint8_t *p, uint64_t offset);
static bool range(uint64_t length, uint64_t offset, uint64_t bytes);

static uint32_t mmio_read32(uintptr_t base, uint32_t offset) {
    return *(volatile uint32_t *)(base + offset);
}

static void mmio_write32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static void mmio_write64(uintptr_t base, uint32_t offset, uint64_t value) {
    mmio_write32(base, offset, (uint32_t)value);
    mmio_write32(base, offset + 4u, (uint32_t)(value >> 32));
}

static bool wait_register(uintptr_t base, uint32_t offset, uint32_t mask,
                          uint32_t expected, uint32_t attempts) {
    for (uint32_t i = 0; i < attempts; ++i) {
        if ((mmio_read32(base, offset) & mask) == expected) return true;
        __asm__ volatile("pause");
    }
    return false;
}

static bool xhci_take_ownership(uintptr_t bar, uint64_t length) {
    uint32_t hcc1 = get32((const uint8_t *)bar, 0x10u);
    uint32_t offset = ((hcc1 >> 16) & 0xffffu) * 4u;
    uint32_t entries = 0;
    while (offset != 0 && range(length, offset, 4u) && entries++ < length / 4u) {
        uint32_t capability = mmio_read32(bar, offset);
        uint8_t id = (uint8_t)capability;
        uint32_t next = ((capability >> 8) & 0xffu) * 4u;
        if (id == 1u) {
            if (!range(length, offset, 8u)) return false;
            /* The OS semaphore occupies the top byte. A byte write preserves
               the adjacent BIOS semaphore as required by the xHCI handoff. */
            *(volatile uint8_t *)(bar + offset + 3u) = 1u;
            __asm__ volatile("mfence" ::: "memory");
            for (uint32_t i = 0; i < 1000000u; ++i) {
                if ((mmio_read32(bar, offset) & (1u << 16)) == 0) return true;
                __asm__ volatile("pause");
            }
            *(volatile uint8_t *)(bar + offset + 3u) = 0;
            __asm__ volatile("mfence" ::: "memory");
            return false;
        }
        if (next == 0) return true;
        if ((next & 3u) != 0 || next > length - offset) return false;
        offset += next;
    }
    return offset == 0;
}

static void zero_dma_page(uint64_t physical) {
    volatile uint64_t *words = (volatile uint64_t *)(uintptr_t)physical;
    for (uint32_t i = 0; i < XHCI_PAGE_SIZE / sizeof(uint64_t); ++i) words[i] = 0;
}

static uint64_t alloc_dma_page(uint64_t hcc1) {
    if (controller.page_count >= XHCI_MAX_OWNED_PAGES) return 0;
    uint64_t page = aether_page_alloc();
    if (page == 0 || (!(hcc1 & 1u) && page > UINT32_MAX - (XHCI_PAGE_SIZE - 1u))) {
        if (page != 0) (void)aether_page_free(page);
        return 0;
    }
    controller.pages[controller.page_count++] = page;
    zero_dma_page(page);
    return page;
}

static uint64_t alloc_dma_pages(uint32_t count, uint64_t hcc1) {
    if (count == 0 || count > XHCI_MAX_OWNED_PAGES - controller.page_count) return 0;
    uint64_t base = aether_page_alloc_contiguous(count);
    if (base == 0 || (!(hcc1 & 1u) &&
        base > UINT32_MAX - ((uint64_t)count * XHCI_PAGE_SIZE - 1u))) {
        if (base != 0)
            for (uint32_t i = 0; i < count; ++i)
                (void)aether_page_free(base + (uint64_t)i * XHCI_PAGE_SIZE);
        return 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uint64_t page = base + (uint64_t)i * XHCI_PAGE_SIZE;
        controller.pages[controller.page_count++] = page;
        zero_dma_page(page);
    }
    return base;
}

static void release_dma_pages(void) {
    while (controller.page_count != 0)
        (void)aether_page_free(controller.pages[--controller.page_count]);
    controller.dcbaa = controller.command_ring = 0;
    controller.event_ring = controller.erst = controller.scratchpad_array = 0;
}

static bool release_owned_dma_page(uint64_t page) {
    if (!page) return true;
    for (uint32_t i = 0; i < controller.page_count; ++i) {
        if (controller.pages[i] != page) continue;
        if (!aether_page_free(page)) return false;
        controller.pages[i] = controller.pages[--controller.page_count];
        return true;
    }
    return false;
}

static bool release_device_dma(struct xhci_device_slot *device) {
    if (!device) return false;
    uint64_t *pages[] = {
        &device->hid_report, &device->hid_ring, &device->descriptor_buffer,
        &device->ep0_ring, &device->input_context, &device->output_context,
    };
    for (uint32_t i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i) {
        if (!*pages) continue;
        if (!release_owned_dma_page(*pages[i])) return false;
        *pages[i] = 0;
    }
    return true;
}

static bool read_event_ring(struct aether_xhci_event *out) {
    volatile struct xhci_trb *ring =
        (volatile struct xhci_trb *)(uintptr_t)controller.event_ring;
    volatile struct xhci_trb *source = &ring[controller.event_dequeue];
    uint32_t control = source->control;
    if ((control & XHCI_TRB_EVENT_CYCLE) != controller.event_cycle) return false;
    __asm__ volatile("lfence" ::: "memory");
    *out = (struct aether_xhci_event) {
        .parameter = source->parameter,
        .status = source->status,
        .control = control,
    };
    if (++controller.event_dequeue == XHCI_RING_TRBS) {
        controller.event_dequeue = 0;
        controller.event_cycle ^= 1u;
    }
    mmio_write64(controller.bar, controller.runtime_offset + 0x20u + 0x18u,
                 (controller.event_ring +
                  (uint64_t)controller.event_dequeue * sizeof(struct xhci_trb)) | 8u);
    return true;
}

static bool defer_event(const struct aether_xhci_event *event) {
    if (controller.pending_count == XHCI_PENDING_EVENTS) return false;
    uint16_t index = (uint16_t)((controller.pending_head + controller.pending_count) %
                                XHCI_PENDING_EVENTS);
    controller.pending[index] = *event;
    ++controller.pending_count;
    return true;
}

static bool pci_config8(const struct aether_pci_device *device, uint16_t offset,
                        uint8_t *value) {
    uint32_t word;
    if (!device || !value || offset > 255u ||
        !aether_pci_read_config32(device, (uint8_t)(offset & ~3u), &word))
        return false;
    *value = (uint8_t)(word >> ((offset & 3u) * 8u));
    return true;
}

bool aether_xhci_enable_interrupts(uint8_t destination, uint8_t vector) {
    if (!controller.ready || controller.interrupts_active || destination == 0xffu ||
        vector < 0x40u || vector >= 0xf0u) return false;
    uint32_t status;
    uint8_t capability;
    if (!aether_pci_read_config32(&controller.pci_device, 4u, &status) ||
        !(status & (1u << 20)) ||
        !pci_config8(&controller.pci_device, 0x34u, &capability)) return false;
    bool visited[64] = {0};
    while (capability) {
        uint8_t id, next;
        if (capability < 0x40u || (capability & 3u) ||
            visited[capability / 4u] ||
            !pci_config8(&controller.pci_device, capability, &id) ||
            !pci_config8(&controller.pci_device, (uint16_t)capability + 1u, &next))
            return false;
        visited[capability / 4u] = true;
        if (id == 0x11u) {
            uint32_t header, table;
            if (capability > 0xf4u ||
                !aether_pci_read_config32(&controller.pci_device, capability, &header) ||
                !aether_pci_read_config32(&controller.pci_device,
                                          (uint8_t)(capability + 4u), &table))
                return false;
            uint16_t control = (uint16_t)(header >> 16);
            unsigned bir = table & 7u;
            uint64_t base, size;
            uint64_t offset = table & ~UINT32_C(7);
            if (bir >= 6u || !aether_pci_memory_bar(&controller.pci_device, bir,
                                                    &base, &size) ||
                offset > size || size - offset < 16u || base > UINT64_MAX - offset)
                return false;
            uintptr_t entry;
            if (!aether_vm_map_mmio(base + offset, 16u, &entry) ||
                !aether_pci_write_config16(&controller.pci_device,
                                           (uint8_t)(capability + 2u),
                                           control | 0xc000u)) return false;
            *(volatile uint32_t *)(entry + 12u) = 1u;
            *(volatile uint32_t *)entry = 0xfee00000u | ((uint32_t)destination << 12);
            *(volatile uint32_t *)(entry + 4u) = 0u;
            *(volatile uint32_t *)(entry + 8u) = vector;
            __asm__ volatile("mfence" ::: "memory");
            *(volatile uint32_t *)(entry + 12u) = 0u;
            (void)*(volatile uint32_t *)(entry + 12u);
            uint16_t enabled_control = (uint16_t)((control | 0x8000u) & ~0x4000u);
            if (!aether_pci_write_config16(&controller.pci_device,
                                           (uint8_t)(capability + 2u),
                                           enabled_control)) return false;
            uint32_t interrupter = controller.runtime_offset + 0x20u;
            mmio_write32(controller.bar, interrupter + 0x04u, 0u);
            controller.interrupts_active = true;
            mmio_write32(controller.bar, interrupter + 0x00u, 2u);
            uint32_t command = mmio_read32(controller.bar,
                                           controller.operational_offset);
            mmio_write32(controller.bar, controller.operational_offset,
                         command | (1u << 2));
            return true;
        }
        capability = next;
    }
    return false;
}

bool aether_xhci_handle_interrupt(void) {
    if (!controller.ready || !controller.interrupts_active) return false;
    uint16_t copied = 0;
    while (controller.pending_count < XHCI_PENDING_EVENTS) {
        struct aether_xhci_event event;
        if (!read_event_ring(&event)) break;
        if (!defer_event(&event)) break;
        ++copied;
    }
    if (copied == 0u) return false;
    return true;
}

static bool post_command(uint8_t type, uint8_t slot_id, uint64_t parameter,
                         uint32_t extra_control, uint64_t *command_pointer) {
    if (!controller.ready || controller.command_enqueue >= XHCI_RING_TRBS - 1u)
        return false;
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)controller.command_ring;
    if (controller.command_enqueue == 0 &&
        controller.command_cycle != controller.command_link_cycle) {
        struct xhci_trb *link = &ring[XHCI_RING_TRBS - 1u];
        link->control = (XHCI_TRB_LINK << 10) | (1u << 1) | controller.command_cycle;
        controller.command_link_cycle = controller.command_cycle;
    }
    uint16_t index = controller.command_enqueue;
    struct xhci_trb *command = &ring[index];
    command->parameter = parameter;
    command->status = 0;
    command->control = ((uint32_t)type << XHCI_TRB_TYPE_SHIFT) |
                       ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT) |
                       extra_control | controller.command_cycle;
    __asm__ volatile("mfence" ::: "memory");
    if (command_pointer)
        *command_pointer = controller.command_ring + (uint64_t)index * sizeof(*command);
    if (++controller.command_enqueue == XHCI_RING_TRBS - 1u) {
        controller.command_enqueue = 0;
        controller.command_cycle ^= 1u;
    }
    mmio_write32(controller.bar, controller.doorbell_offset, 0u);
    return true;
}

static bool post_control_in_async(struct xhci_device_slot *device, uint64_t setup,
                                  uint16_t length, uint64_t *completion_trb) {
    if (!device || !completion_trb || !device->ep0_ring || !device->slot_id ||
        length == 0 || length > XHCI_PAGE_SIZE) return false;
    if (device->ep0_enqueue > XHCI_RING_TRBS - 4u) {
        device->ep0_enqueue = 0;
        device->ep0_cycle ^= 1u;
    }
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)device->ep0_ring;
    uint16_t start = device->ep0_enqueue;
    uint32_t cycle = device->ep0_cycle;
    ring[start] = (struct xhci_trb) {
        .parameter = setup,
        .status = 8u,
        .control = (XHCI_TRB_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IDT | XHCI_TRB_CHAIN | (3u << 16) | cycle,
    };
    ring[start + 1u] = (struct xhci_trb) {
        .parameter = device->descriptor_buffer,
        .status = length,
        .control = (XHCI_TRB_DATA_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_DIRECTION_IN | XHCI_TRB_CHAIN | cycle,
    };
    ring[start + 2u] = (struct xhci_trb) {
        .control = (XHCI_TRB_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IOC | cycle,
    };
    ring[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = device->ep0_ring,
        .control = (XHCI_TRB_LINK << XHCI_TRB_TYPE_SHIFT) | (1u << 1) | cycle,
    };
    device->ep0_enqueue = (uint16_t)(start + 3u);
    if (device->ep0_enqueue == XHCI_RING_TRBS - 1u) {
        device->ep0_enqueue = 0;
        device->ep0_cycle ^= 1u;
    }
    *completion_trb = device->ep0_ring +
                      (uint64_t)(start + 2u) * sizeof(struct xhci_trb);
    __asm__ volatile("mfence" ::: "memory");
    mmio_write32(controller.bar,
                 controller.doorbell_offset + (uint32_t)device->slot_id * 4u, 1u);
    return true;
}

static bool post_control_out_async(struct xhci_device_slot *device, uint64_t setup,
                                   uint64_t *completion_trb) {
    if (!device || !completion_trb || !device->ep0_ring || !device->slot_id)
        return false;
    if (device->ep0_enqueue > XHCI_RING_TRBS - 3u) {
        device->ep0_enqueue = 0;
        device->ep0_cycle ^= 1u;
    }
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)device->ep0_ring;
    uint16_t start = device->ep0_enqueue;
    uint32_t cycle = device->ep0_cycle;
    ring[start] = (struct xhci_trb) {
        .parameter = setup,
        .status = 8u,
        .control = (XHCI_TRB_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IDT | XHCI_TRB_CHAIN | cycle,
    };
    ring[start + 1u] = (struct xhci_trb) {
        .control = (XHCI_TRB_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IOC | XHCI_TRB_DIRECTION_IN | cycle,
    };
    ring[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = device->ep0_ring,
        .control = (XHCI_TRB_LINK << XHCI_TRB_TYPE_SHIFT) | (1u << 1) | cycle,
    };
    device->ep0_enqueue = (uint16_t)(start + 2u);
    if (device->ep0_enqueue == XHCI_RING_TRBS - 1u) {
        device->ep0_enqueue = 0;
        device->ep0_cycle ^= 1u;
    }
    *completion_trb = device->ep0_ring +
                      (uint64_t)(start + 1u) * sizeof(struct xhci_trb);
    __asm__ volatile("mfence" ::: "memory");
    mmio_write32(controller.bar,
                 controller.doorbell_offset + (uint32_t)device->slot_id * 4u, 1u);
    return true;
}

static bool submit_command(uint8_t type, uint8_t slot_id, uint64_t parameter,
                           uint32_t extra_control,
                           struct aether_xhci_event *completion) {
    uint64_t expected_pointer;
    if (!post_command(type, slot_id, parameter, extra_control, &expected_pointer))
        return false;
    for (uint32_t attempt = 0; attempt < 10000000u; ++attempt) {
        struct aether_xhci_event event;
        if (!read_event_ring(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        uint32_t event_type = (event.control >> 10) & 0x3fu;
        if (event_type == XHCI_TRB_COMMAND_COMPLETION_EVENT &&
            event.parameter == expected_pointer) {
            if (completion) *completion = event;
            return ((event.status >> 24) & 0xffu) == 1u;
        }
        if (!defer_event(&event)) return false;
    }
    return false;
}

bool aether_xhci_enable_slot(uint8_t *slot_id) {
    if (!slot_id) return false;
    struct aether_xhci_event completion;
    if (!submit_command(XHCI_TRB_ENABLE_SLOT, 0, 0, 0, &completion)) return false;
    uint8_t slot = (uint8_t)(completion.control >> 24);
    if (slot == 0 || slot > controller.max_slots) return false;
    *slot_id = slot;
    return true;
}

bool aether_xhci_disable_slot(uint8_t slot_id) {
    if (slot_id == 0 || slot_id > controller.max_slots) return false;
    return submit_command(XHCI_TRB_DISABLE_SLOT, slot_id, 0, 0, 0);
}

static uint32_t root_port_offset(const struct aether_xhci_capabilities *caps,
                                 uint8_t port) {
    return caps->ports_offset + ((uint32_t)port - 1u) * 0x10u;
}

bool aether_xhci_find_boot_hid(const uint8_t *descriptor, uint16_t length,
                               struct aether_xhci_hid_interface *interface) {
    if (!descriptor || !interface || length < 9u || descriptor[0] < 9u ||
        descriptor[1] != 2u) return false;
    uint16_t total = (uint16_t)(descriptor[2] | (uint16_t)descriptor[3] << 8);
    if (total < descriptor[0] || total > length || descriptor[4] == 0 ||
        descriptor[5] == 0) return false;

    uint8_t configuration_value = descriptor[5];
    uint8_t class_code = 0, subclass = 0, protocol = 0, interface_number = 0;
    uint8_t expected_endpoints = 0, found_endpoints = 0;
    bool candidate = false, hid_descriptor_seen = false;
    for (uint16_t offset = descriptor[0]; offset < total;) {
        if ((uint32_t)total - offset < 2u) return false;
        uint8_t size = descriptor[offset];
        uint8_t type = descriptor[offset + 1u];
        if (size < 2u || size > total - offset) return false;
        if (type == 4u) {
            if (size < 9u) return false;
            /* Boot protocol interfaces require their default alternate setting. */
            interface_number = descriptor[offset + 2u];
            bool alternate_zero = descriptor[offset + 3u] == 0u;
            expected_endpoints = descriptor[offset + 4u];
            class_code = descriptor[offset + 5u];
            subclass = descriptor[offset + 6u];
            protocol = descriptor[offset + 7u];
            candidate = alternate_zero && class_code == 3u && subclass == 1u &&
                        (protocol == 1u || protocol == 2u) && expected_endpoints != 0;
            found_endpoints = 0;
            hid_descriptor_seen = false;
        } else if (type == 0x21u && candidate) {
            if (size < 9u) return false;
            uint8_t subordinate = descriptor[offset + 5u];
            if ((uint16_t)size < 6u + (uint16_t)subordinate * 3u) return false;
            for (uint8_t entry = 0; entry < subordinate; ++entry) {
                uint16_t item = (uint16_t)offset + 6u + (uint16_t)entry * 3u;
                uint16_t report_length = (uint16_t)(descriptor[item + 1u] |
                                                    (uint16_t)descriptor[item + 2u] << 8);
                if (descriptor[item] == 0x22u && report_length != 0)
                    hid_descriptor_seen = true;
            }
        } else if (type == 5u && candidate) {
            if (size < 7u) return false;
            ++found_endpoints;
            uint8_t address = descriptor[offset + 2u];
            uint8_t attributes = descriptor[offset + 3u] & 3u;
            uint16_t packet = (uint16_t)(descriptor[offset + 4u] |
                                         (uint16_t)descriptor[offset + 5u] << 8);
            uint8_t interval = descriptor[offset + 6u];
            packet &= 0x07ffu;
            uint16_t boot_report_minimum = protocol == 1u ? 8u : 3u;
            if (hid_descriptor_seen && (address & 0x80u) &&
                (address & 0x70u) == 0u && (address & 0x0fu) != 0u &&
                attributes == 3u && packet >= boot_report_minimum &&
                packet <= 1024u && interval != 0) {
                *interface = (struct aether_xhci_hid_interface) {
                    .configuration_value = configuration_value,
                    .interface_number = interface_number,
                    .protocol = protocol,
                    .endpoint_address = address,
                    .max_packet_size = packet,
                    .interval = interval,
                };
                return true;
            }
            if (found_endpoints >= expected_endpoints) candidate = false;
        }
        offset = (uint16_t)(offset + size);
    }
    return false;
}

bool aether_xhci_encode_interrupt_interval(uint8_t speed, uint8_t b_interval,
                                           uint8_t *interval_field) {
    if (!interval_field || b_interval == 0) return false;
    if (speed == 1u || speed == 2u) {
        /* USB 2.0 restricts low-speed interrupt endpoints to 10-255 ms. */
        if (speed == 2u && b_interval < 10u) return false;
        /* Full/low-speed bInterval is in 1 ms frames. xHCI stores the
           interval in 125 us units rounded down to a power of two. */
        uint16_t microframes = (uint16_t)b_interval * 8u;
        uint8_t exponent = 0;
        while (microframes > 1u) {
            microframes >>= 1;
            ++exponent;
        }
        if (exponent > 15u) return false;
        *interval_field = exponent;
        return true;
    }
    if ((speed == 3u || speed == 4u) && b_interval <= 16u) {
        *interval_field = (uint8_t)(b_interval - 1u);
        return true;
    }
    return false;
}

bool aether_xhci_hid_endpoint_parameters(
    uint8_t speed, const struct aether_xhci_hid_interface *hid,
    uint8_t *device_context_index, uint8_t *interval_field) {
    if (!hid || !device_context_index || !interval_field ||
        (hid->protocol != 1u && hid->protocol != 2u) ||
        (hid->endpoint_address & 0x70u) != 0u ||
        (hid->endpoint_address & 0x80u) == 0u) return false;
    uint8_t endpoint_number = hid->endpoint_address & 0x0fu;
    if (endpoint_number == 0u) return false;
    uint16_t minimum = hid->protocol == 1u ? 8u : 3u;
    uint16_t maximum;
    if (speed == 1u) maximum = 64u;
    else if (speed == 2u) maximum = 8u;
    else if (speed == 3u || speed == 4u) maximum = 1024u;
    else return false;
    if (hid->max_packet_size < minimum || hid->max_packet_size > maximum ||
        !aether_xhci_encode_interrupt_interval(speed, hid->interval,
                                               interval_field)) return false;
    *device_context_index = (uint8_t)(endpoint_number * 2u + 1u);
    return *device_context_index <= 31u;
}

static uint32_t portsc_writable_state(uint32_t value) {
    /* PORTSC change bits are RW1C. Never echo them while changing PR. */
    return value & (XHCI_PORTSC_POWER | XHCI_PORTSC_WAKE_MASK);
}

static bool reset_root_port(const struct aether_xhci_capabilities *caps,
                            uint8_t port, uint8_t *speed) {
    uint32_t offset = root_port_offset(caps, port);
    uint32_t status = mmio_read32(controller.bar, offset);
    if (!(status & XHCI_PORTSC_CONNECTED) || (status & (1u << 3))) return false;

    /* Clear stale change indications first. Writing zero to every other RW1C
       flag leaves it untouched, while preserving port power and wake policy. */
    mmio_write32(controller.bar, offset,
                 portsc_writable_state(status) |
                     (status & XHCI_PORTSC_CHANGE_MASK));
    status = mmio_read32(controller.bar, offset);
    if (!(status & XHCI_PORTSC_CONNECTED) || (status & (1u << 3))) return false;
    mmio_write32(controller.bar, offset,
                 portsc_writable_state(status) | XHCI_PORTSC_RESET);

    for (uint32_t attempt = 0; attempt < 50000000u; ++attempt) {
        status = mmio_read32(controller.bar, offset);
        if (!(status & XHCI_PORTSC_CONNECTED)) return false;
        if (!(status & XHCI_PORTSC_RESET) &&
            (status & XHCI_PORTSC_RESET_CHANGE)) {
            uint8_t current_speed = (uint8_t)((status & XHCI_PORTSC_SPEED_MASK) >> 10);
            if (!(status & XHCI_PORTSC_ENABLED) || current_speed == 0) return false;
            /* Acknowledge only the reset-complete change observed above. */
            mmio_write32(controller.bar, offset,
                         portsc_writable_state(status) | XHCI_PORTSC_RESET_CHANGE);
            *speed = current_speed;
            return true;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static bool begin_hotplug_port_reset(uint8_t port) {
    uint32_t offset = controller.ports_offset + ((uint32_t)port - 1u) * 0x10u;
    uint32_t status = mmio_read32(controller.bar, offset);
    if (!(status & XHCI_PORTSC_CONNECTED) || (status & (1u << 3))) return false;
    mmio_write32(controller.bar, offset,
                 portsc_writable_state(status) | (status & XHCI_PORTSC_CHANGE_MASK));
    status = mmio_read32(controller.bar, offset);
    if (!(status & XHCI_PORTSC_CONNECTED) || (status & (1u << 3))) return false;
    mmio_write32(controller.bar, offset,
                 portsc_writable_state(status) | XHCI_PORTSC_RESET);
    return true;
}

static uint16_t default_ep0_packet_size(uint8_t speed) {
    switch (speed) {
    case 1u: /* Full speed */
    case 2u: /* Low speed */
        return 8u;
    case 3u: /* High speed */
        return 64u;
    case 4u: /* SuperSpeed */
        return 512u;
    default:
        return 0;
    }
}

static bool prepare_hotplug_slot(uint8_t port, uint8_t speed, uint8_t slot_id) {
    struct xhci_device_slot *device = &controller.devices[slot_id];
    *device = (struct xhci_device_slot) {
        .active = true,
        .connected = true,
        .slot_id = slot_id,
        .port = port,
        .speed = speed,
        .ep0_max_packet = default_ep0_packet_size(speed),
        .ep0_cycle = 1u,
        .hid_cycle = 1u,
    };
    controller.occupied_ports[port] = true;
    uint32_t hcc1 = mmio_read32(controller.bar, 0x10u);
    device->output_context = alloc_dma_page(hcc1);
    device->input_context = alloc_dma_page(hcc1);
    device->ep0_ring = alloc_dma_page(hcc1);
    device->descriptor_buffer = alloc_dma_page(hcc1);
    device->hid_ring = alloc_dma_page(hcc1);
    device->hid_report = alloc_dma_page(hcc1);
    if (!device->output_context || !device->input_context || !device->ep0_ring ||
        !device->descriptor_buffer || !device->hid_ring || !device->hid_report ||
        device->ep0_max_packet == 0) {
        device->cleanup_needed = true;
        return false;
    }

    uint32_t *input = (uint32_t *)(uintptr_t)device->input_context;
    uint32_t *slot = (uint32_t *)(void *)((uint8_t *)(uintptr_t)device->input_context +
                                          controller.context_size);
    uint32_t *ep0 = (uint32_t *)(void *)((uint8_t *)(uintptr_t)device->input_context +
                                         2u * controller.context_size);
    input[1] = 3u; /* Add Slot Context and Endpoint 0 Context. */
    slot[0] = ((uint32_t)speed << 20) | (1u << 27);
    slot[1] = (uint32_t)port << 16;
    ep0[1] = (3u << 1) | (4u << 3) |
             ((uint32_t)device->ep0_max_packet << 16);
    ep0[2] = device->ep0_ring | 1u;
    ep0[4] = 8u;
    ((uint64_t *)(uintptr_t)controller.dcbaa)[slot_id] = device->output_context;
    __asm__ volatile("mfence" ::: "memory");
    if (!post_command(XHCI_TRB_ADDRESS_DEVICE, slot_id, device->input_context,
                      0, &device->address_trb)) {
        device->cleanup_needed = true;
        return false;
    }
    device->address_pending = true;
    return true;
}

static bool valid_ep0_packet_size(uint8_t speed, uint8_t descriptor_value) {
    switch (speed) {
    case 1u:
        return descriptor_value == 8u || descriptor_value == 16u ||
               descriptor_value == 32u || descriptor_value == 64u;
    case 2u:
        return descriptor_value == 8u;
    case 3u:
        return descriptor_value == 64u;
    case 4u:
        return descriptor_value == 9u;
    default:
        return false;
    }
}

static bool control_in(uint8_t slot_id, uint64_t ring_address,
                       uint64_t buffer_address, uint64_t setup,
                       uint16_t length, uint16_t *enqueue, uint8_t *cycle,
                       uint16_t *actual_bytes) {
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)ring_address;
    if (!enqueue || !cycle || !actual_bytes || length == 0 || length > 4096u)
        return false;
    if (*enqueue > XHCI_RING_TRBS - 4u) {
        *enqueue = 0;
        *cycle ^= 1u;
    }
    uint16_t start = *enqueue;
    uint32_t trb_cycle = *cycle;
    ring[start] = (struct xhci_trb) {
        .parameter = setup,
        .status = 8u,
        .control = (XHCI_TRB_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IDT | XHCI_TRB_CHAIN | (3u << 16) | trb_cycle,
    };
    ring[start + 1u] = (struct xhci_trb) {
        .parameter = buffer_address,
        .status = length,
        .control = (XHCI_TRB_DATA_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_DIRECTION_IN | XHCI_TRB_CHAIN | trb_cycle,
    };
    ring[start + 2u] = (struct xhci_trb) {
        .control = (XHCI_TRB_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) | XHCI_TRB_IOC |
                   trb_cycle,
    };
    ring[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = ring_address,
        .control = (XHCI_TRB_LINK << XHCI_TRB_TYPE_SHIFT) | (1u << 1) | trb_cycle,
    };
    *enqueue = (uint16_t)(start + 3u);
    if (*enqueue == XHCI_RING_TRBS - 1u) {
        *enqueue = 0;
        *cycle ^= 1u;
    }
    __asm__ volatile("mfence" ::: "memory");
    mmio_write32(controller.bar,
                 controller.doorbell_offset + (uint32_t)slot_id * 4u, 1u);

    uint64_t expected = ring_address +
                        (uint64_t)(start + 2u) * sizeof(struct xhci_trb);
    for (uint32_t attempt = 0; attempt < 10000000u; ++attempt) {
        struct aether_xhci_event event;
        if (!read_event_ring(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        uint8_t event_type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t event_slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        if (event_type == XHCI_TRB_TRANSFER_EVENT && event_slot == slot_id &&
            event.parameter == expected) {
            uint32_t residual = event.status & 0x00ffffffu;
            if (((event.status >> 24) & 0xffu) != 1u || residual > length)
                return false;
            *actual_bytes = (uint16_t)(length - residual);
            return true;
        }
        if (!defer_event(&event)) return false;
    }
    return false;
}

static bool control_out_no_data(uint8_t slot_id, uint64_t ring_address,
                                uint64_t setup, uint16_t *enqueue,
                                uint8_t *cycle) {
    if (!enqueue || !cycle) return false;
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)ring_address;
    if (*enqueue > XHCI_RING_TRBS - 3u) {
        *enqueue = 0;
        *cycle ^= 1u;
    }
    uint16_t start = *enqueue;
    uint32_t trb_cycle = *cycle;
    ring[start] = (struct xhci_trb) {
        .parameter = setup,
        .status = 8u,
        .control = (XHCI_TRB_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IDT | XHCI_TRB_CHAIN | trb_cycle,
    };
    ring[start + 1u] = (struct xhci_trb) {
        .control = (XHCI_TRB_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) |
                   XHCI_TRB_IOC | XHCI_TRB_DIRECTION_IN | trb_cycle,
    };
    ring[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = ring_address,
        .control = (XHCI_TRB_LINK << XHCI_TRB_TYPE_SHIFT) | (1u << 1) | trb_cycle,
    };
    *enqueue = (uint16_t)(start + 2u);
    if (*enqueue == XHCI_RING_TRBS - 1u) {
        *enqueue = 0;
        *cycle ^= 1u;
    }
    __asm__ volatile("mfence" ::: "memory");
    mmio_write32(controller.bar,
                 controller.doorbell_offset + (uint32_t)slot_id * 4u, 1u);

    uint64_t expected = ring_address +
                        (uint64_t)(start + 1u) * sizeof(struct xhci_trb);
    for (uint32_t attempt = 0; attempt < 10000000u; ++attempt) {
        struct aether_xhci_event event;
        if (!read_event_ring(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t event_slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        if (type == XHCI_TRB_TRANSFER_EVENT && event_slot == slot_id) {
            controller.last_transfer_code = (uint8_t)(event.status >> 24);
            if (event.parameter == expected)
                return controller.last_transfer_code == 1u;
            return false;
        }
        if (!defer_event(&event)) return false;
    }
    return false;
}

static bool set_configuration(uint8_t slot_id, uint64_t ring_address,
                              uint8_t configuration, uint16_t *enqueue,
                              uint8_t *cycle) {
    uint64_t setup = UINT64_C(0x0900) | ((uint64_t)configuration << 16);
    return configuration != 0 &&
           control_out_no_data(slot_id, ring_address, setup, enqueue, cycle);
}

static bool set_hid_boot_protocol(uint8_t slot_id, uint64_t ring_address,
                                  uint8_t interface_number, uint16_t *enqueue,
                                  uint8_t *cycle) {
    /* HID class request: SET_PROTOCOL(boot), wValue=0, wIndex=interface. */
    uint64_t setup = UINT64_C(0x0b21) | ((uint64_t)interface_number << 32);
    return control_out_no_data(slot_id, ring_address, setup, enqueue, cycle);
}

static bool prepare_boot_hid_endpoint_context(
    uint64_t input_address, uint64_t output_address, uint64_t ring_address,
    uint8_t speed, const struct aether_xhci_hid_interface *hid) {
    uint8_t interval_field = 0, dci = 0;
    if (!aether_xhci_hid_endpoint_parameters(speed, hid, &dci,
                                             &interval_field)) return false;
    uint8_t *input = (uint8_t *)(uintptr_t)input_address;
    uint32_t *control = (uint32_t *)(void *)input;
    uint32_t *slot = (uint32_t *)(void *)(input + controller.context_size);
    uint32_t *endpoint = (uint32_t *)(void *)(input +
                                      (uint32_t)(dci + 1u) * controller.context_size);
    /* Configure Endpoint consumes the Input Slot Context and the selected
       endpoint context. Other endpoint contexts are deliberately zeroed. */
    for (uint32_t i = 0; i < controller.context_size / sizeof(uint32_t); ++i)
        slot[i] = ((uint32_t *)(uintptr_t)output_address)[i];
    slot[0] = (slot[0] & 0x07ffffffu) | ((uint32_t)(dci + 1u) << 27);
    control[1] = (1u << 0) | (1u << dci); /* A0 slot context, A{DCI}. */
    endpoint[0] = (uint32_t)interval_field << 16;
    endpoint[1] = (3u << 1) | (7u << 3) |
                  ((uint32_t)hid->max_packet_size << 16);
    endpoint[2] = ring_address | 1u;
    endpoint[4] = hid->max_packet_size;
    __asm__ volatile("mfence" ::: "memory");
    return true;
}

static bool configure_boot_hid_endpoint(uint8_t slot_id, uint64_t input_address,
                                        uint64_t output_address, uint64_t ring_address,
                                        uint8_t speed,
                                        const struct aether_xhci_hid_interface *hid) {
    return prepare_boot_hid_endpoint_context(input_address, output_address,
                                             ring_address, speed, hid) &&
           submit_command(XHCI_TRB_CONFIGURE_ENDPOINT, slot_id, input_address, 0, 0);
}

static bool post_hid_interrupt_in(struct xhci_device_slot *device) {
    if (!device || !device->slot_id || !device->hid_ring ||
        device->hid.max_packet_size == 0 || device->hid.max_packet_size > 1024u ||
        device->hid_enqueue >= XHCI_RING_TRBS - 1u) return false;
    struct xhci_trb *ring = (struct xhci_trb *)(uintptr_t)device->hid_ring;
    uint16_t index = device->hid_enqueue;
    uint32_t trb_cycle = device->hid_cycle;
    ring[index] = (struct xhci_trb) {
        .parameter = device->hid_report,
        .status = device->hid.max_packet_size,
        .control = (1u << XHCI_TRB_TYPE_SHIFT) | XHCI_TRB_IOC | trb_cycle,
    };
    ring[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = device->hid_ring,
        .control = (XHCI_TRB_LINK << XHCI_TRB_TYPE_SHIFT) | (1u << 1) | trb_cycle,
    };
    device->hid_wait_index = index;
    device->hid_transfer_pending = true;
    if (++device->hid_enqueue == XHCI_RING_TRBS - 1u) {
        device->hid_enqueue = 0;
        device->hid_cycle ^= 1u;
    }
    __asm__ volatile("mfence" ::: "memory");
    uint8_t endpoint_number = device->hid.endpoint_address & 0x0fu;
    uint8_t dci = (uint8_t)(endpoint_number * 2u + 1u);
    mmio_write32(controller.bar,
                 controller.doorbell_offset + (uint32_t)device->slot_id * 4u, dci);
    return true;
}

static bool fetch_device_descriptor(uint8_t slot_id, uint64_t ring_address,
                                    uint64_t buffer_address, uint8_t speed,
                                    uint16_t *enqueue, uint8_t *cycle,
                                    uint8_t *actual_bytes) {
    uint8_t *descriptor = (uint8_t *)(uintptr_t)buffer_address;
    uint16_t length = speed == 1u ? 8u : 18u;
    uint16_t actual;
    uint64_t setup = UINT64_C(0x80) | (UINT64_C(6) << 8) |
                     (UINT64_C(0x0100) << 16) | ((uint64_t)length << 48);
    if (!control_in(slot_id, ring_address, buffer_address, setup, length,
                    enqueue, cycle, &actual) || actual != length ||
        descriptor[0] < 18u || descriptor[1] != 1u ||
        !valid_ep0_packet_size(speed, descriptor[7])) return false;
    *actual_bytes = (uint8_t)actual;
    return true;
}

bool aether_xhci_enumerate_port(const struct aether_xhci_capabilities *caps,
                                uint8_t port,
                                struct aether_xhci_device *device) {
    if (!caps || !device || !controller.ready || controller.bar != caps->mapped_address ||
        port == 0 || port > caps->max_ports) return false;
    for (uint16_t id = 1; id <= controller.max_slots; ++id)
        if (controller.devices[id].active && controller.devices[id].port == port)
            return false;
    uint8_t speed;
    if (!reset_root_port(caps, port, &speed)) return false;
    uint16_t packet_size = default_ep0_packet_size(speed);
    if (packet_size == 0) return false;

    uint8_t slot_id;
    if (!aether_xhci_enable_slot(&slot_id)) return false;
    uint64_t hcc1 = mmio_read32(controller.bar, 0x10u);
    uint64_t output_context = alloc_dma_page(hcc1);
    uint64_t input_context = alloc_dma_page(hcc1);
    uint64_t ep0_ring = alloc_dma_page(hcc1);
    uint64_t descriptor_buffer = alloc_dma_page(hcc1);
    uint64_t hid_ring = alloc_dma_page(hcc1);
    uint64_t hid_report = alloc_dma_page(hcc1);
    if (!output_context || !input_context || !ep0_ring || !descriptor_buffer ||
        !hid_ring || !hid_report) goto fail_slot;

    uint8_t *input = (uint8_t *)(uintptr_t)input_context;
    uint32_t *control = (uint32_t *)(void *)input;
    uint32_t *slot = (uint32_t *)(void *)(input + controller.context_size);
    uint32_t *ep0 = (uint32_t *)(void *)(input + 2u * controller.context_size);
    control[1] = 3u; /* Add Slot Context and Endpoint 0 Context. */
    slot[0] = ((uint32_t)speed << 20) | (1u << 27); /* one Context Entry */
    slot[1] = (uint32_t)port << 16; /* direct root-hub attachment */
    ep0[1] = (3u << 1) | (4u << 3) | ((uint32_t)packet_size << 16);
    ep0[2] = ep0_ring | 1u; /* initial Transfer Ring Cycle State */
    ep0[4] = 8u; /* control endpoint Average TRB Length */
    ((uint64_t *)(uintptr_t)controller.dcbaa)[slot_id] = output_context;
    __asm__ volatile("mfence" ::: "memory");

    if (!submit_command(XHCI_TRB_ADDRESS_DEVICE, slot_id, input_context, 0, 0))
        goto fail_slot;
    uint32_t *output_slot = (uint32_t *)(uintptr_t)output_context;
    if (((output_slot[3] >> 27) & 0x1fu) != 2u) goto fail_slot;

    uint8_t descriptor_bytes;
    uint16_t ep0_enqueue = 0;
    uint8_t ep0_cycle = 1;
    if (!fetch_device_descriptor(slot_id, ep0_ring, descriptor_buffer, speed,
                                 &ep0_enqueue, &ep0_cycle,
                                 &descriptor_bytes)) goto fail_slot;
    uint8_t *descriptor = (uint8_t *)(uintptr_t)descriptor_buffer;
    uint16_t vendor_id = (uint16_t)(descriptor[8] | (uint16_t)descriptor[9] << 8);
    uint16_t product_id = (uint16_t)(descriptor[10] | (uint16_t)descriptor[11] << 8);
    uint64_t config_setup = UINT64_C(0x80) | (UINT64_C(6) << 8) |
                            (UINT64_C(0x0200) << 16) | (UINT64_C(512) << 48);
    uint16_t config_bytes = 0;
    struct aether_xhci_hid_interface hid = {0};
    bool has_boot_hid = control_in(slot_id, ep0_ring, descriptor_buffer,
                                   config_setup, 512u, &ep0_enqueue, &ep0_cycle,
                                   &config_bytes) &&
                        aether_xhci_find_boot_hid(
                            (const uint8_t *)(uintptr_t)descriptor_buffer, config_bytes,
                                                  &hid);
    uint8_t hid_setup_stage = 0;
    if (has_boot_hid) {
        hid_setup_stage = 1;
        if (configure_boot_hid_endpoint(slot_id, input_context, output_context,
                                        hid_ring, speed, &hid)) {
            hid_setup_stage = 2;
            if (set_configuration(slot_id, ep0_ring, hid.configuration_value,
                                  &ep0_enqueue, &ep0_cycle)) {
                hid_setup_stage = 3;
                if (set_hid_boot_protocol(slot_id, ep0_ring, hid.interface_number,
                                          &ep0_enqueue, &ep0_cycle))
                    hid_setup_stage = 4u;
            } else hid_setup_stage = (uint8_t)(20u + controller.last_transfer_code);
        }
    }
    if (slot_id > controller.max_slots) goto fail_slot;
    struct xhci_device_slot *state = &controller.devices[slot_id];
    *state = (struct xhci_device_slot) {
        .active = true,
        .connected = true,
        .slot_id = slot_id,
        .port = port,
        .speed = speed,
        .ep0_max_packet = packet_size,
        .vendor_id = vendor_id,
        .product_id = product_id,
        .output_context = output_context,
        .input_context = input_context,
        .ep0_ring = ep0_ring,
        .descriptor_buffer = descriptor_buffer,
        .hid_ring = hid_ring,
        .hid_report = hid_report,
        .ep0_enqueue = ep0_enqueue,
        .ep0_cycle = ep0_cycle,
        .hid_cycle = 1u,
        .hid = hid,
    };
    controller.occupied_ports[port] = true;
    if (hid_setup_stage == 4u &&
        !post_hid_interrupt_in(state)) {
        hid_setup_stage = 5u;
        state->hid_transfer_pending = false;
    }
    *device = (struct aether_xhci_device) {
        .slot_id = slot_id,
        .port = port,
        .speed = speed,
        .ep0_max_packet = state->ep0_max_packet,
        .vendor_id = state->vendor_id,
        .product_id = state->product_id,
        .descriptor_bytes = descriptor_bytes,
        .has_boot_hid = hid_setup_stage == 4u,
        .hid_setup_stage = hid_setup_stage,
        .hid = state->hid,
    };
    return true;

fail_slot:
    if (aether_xhci_disable_slot(slot_id)) {
        ((uint64_t *)(uintptr_t)controller.dcbaa)[slot_id] = 0;
        uint64_t pages[] = {hid_report, hid_ring, descriptor_buffer,
                            ep0_ring, input_context, output_context};
        for (uint32_t i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i)
            if (pages[i]) (void)release_owned_dma_page(pages[i]);
    }
    return false;
}

bool aether_xhci_initialize(const struct aether_xhci_capabilities *caps) {
    if (!caps || !caps->mapped_address || caps->bar_length < 0x1000u ||
        caps->max_slots == 0 || !range(caps->bar_length, 0x08u, 0x0cu) ||
        !range(caps->bar_length, caps->operational_offset, 0x40u) ||
        !range(caps->bar_length, (uint64_t)caps->runtime_offset + 0x20u, 0x20u) ||
        !range(caps->bar_length, caps->doorbell_offset, 4u))
        return false;
    if (controller.ready) return controller.bar == caps->mapped_address;
    if (controller.quarantined) return false;
    controller.bar = caps->mapped_address;
    controller.operational_offset = caps->operational_offset;
    controller.pci_device = caps->pci_device;
    controller.runtime_offset = caps->runtime_offset;
    controller.doorbell_offset = caps->doorbell_offset;
    controller.ports_offset = caps->ports_offset;
    controller.max_slots = caps->max_slots;
    controller.max_ports = caps->max_ports;
    controller.context_size = (mmio_read32(controller.bar, 0x10u) & (1u << 2)) ? 64u : 32u;
    for (uint16_t slot = 0; slot < XHCI_SLOT_COUNT; ++slot)
        controller.devices[slot] = (struct xhci_device_slot){0};
    controller.command_enqueue = 0;
    controller.command_cycle = 1;
    controller.command_link_cycle = 1;
    controller.pending_head = controller.pending_count = 0;
    uint32_t hcc1 = mmio_read32(controller.bar, 0x10u);
    uint32_t hcs2 = mmio_read32(controller.bar, 0x08u);
    uint32_t scratchpads = ((hcs2 >> 27) & 0x1fu) << 5 |
                           ((hcs2 >> 21) & 0x1fu);

    controller.dcbaa = alloc_dma_page(hcc1);
    controller.command_ring = alloc_dma_page(hcc1);
    controller.event_ring = alloc_dma_page(hcc1);
    controller.erst = alloc_dma_page(hcc1);
    if (!controller.dcbaa || !controller.command_ring || !controller.event_ring ||
        !controller.erst) goto fail;
    if (scratchpads != 0) {
        uint32_t list_pages = (scratchpads * sizeof(uint64_t) + XHCI_PAGE_SIZE - 1u) /
                              XHCI_PAGE_SIZE;
        controller.scratchpad_array = alloc_dma_pages(list_pages, hcc1);
        if (!controller.scratchpad_array) goto fail;
        uint64_t *list = (uint64_t *)(uintptr_t)controller.scratchpad_array;
        for (uint32_t i = 0; i < scratchpads; ++i) {
            uint64_t page = alloc_dma_page(hcc1);
            if (!page) goto fail;
            list[i] = page;
        }
        ((uint64_t *)(uintptr_t)controller.dcbaa)[0] = controller.scratchpad_array;
    }

    struct xhci_trb *command = (struct xhci_trb *)(uintptr_t)controller.command_ring;
    command[XHCI_RING_TRBS - 1u] = (struct xhci_trb) {
        .parameter = controller.command_ring,
        .control = XHCI_TRB_EVENT_CYCLE | (1u << 1) | (XHCI_TRB_LINK << 10),
    };
    struct xhci_erst_entry *erst =
        (struct xhci_erst_entry *)(uintptr_t)controller.erst;
    erst[0] = (struct xhci_erst_entry) {
        .base = controller.event_ring,
        .size = XHCI_RING_TRBS,
    };
    __asm__ volatile("mfence" ::: "memory");

    if (!xhci_take_ownership(controller.bar, caps->bar_length)) goto fail;
    uint32_t operational = caps->operational_offset;
    uint32_t command_register = operational;
    uint32_t status_register = operational + 4u;
    if (!wait_register(controller.bar, status_register, XHCI_USBSTS_CNR, 0, 1000000u))
        goto fail;
    if (!(mmio_read32(controller.bar, status_register) & XHCI_USBSTS_HCHALTED)) {
        mmio_write32(controller.bar, command_register,
                     mmio_read32(controller.bar, command_register) & ~XHCI_USBCMD_RUN);
        if (!wait_register(controller.bar, status_register, XHCI_USBSTS_HCHALTED,
                           XHCI_USBSTS_HCHALTED, 1000000u)) goto fail;
    }
    mmio_write32(controller.bar, command_register, XHCI_USBCMD_RESET);
    if (!wait_register(controller.bar, command_register, XHCI_USBCMD_RESET, 0,
                       10000000u) ||
        !wait_register(controller.bar, status_register, XHCI_USBSTS_CNR, 0,
                       10000000u)) goto fail;
    if ((mmio_read32(controller.bar, operational + 8u) & 1u) == 0) goto fail;

    uint32_t pci_command;
    if (!aether_pci_read_config32(&caps->pci_device, 4u, &pci_command) ||
        !aether_pci_write_config16(&caps->pci_device, 4u,
                                   (uint16_t)pci_command | 0x0006u)) goto fail;
    mmio_write32(controller.bar, operational + 0x38u, caps->max_slots);
    mmio_write64(controller.bar, operational + 0x30u, controller.dcbaa);
    mmio_write64(controller.bar, operational + 0x18u,
                 controller.command_ring | 1u);
    uint32_t interrupter = caps->runtime_offset + 0x20u;
    mmio_write32(controller.bar, interrupter + 0x00u, 0);
    mmio_write32(controller.bar, interrupter + 0x04u, 0);
    mmio_write32(controller.bar, interrupter + 0x08u, 1u);
    mmio_write64(controller.bar, interrupter + 0x18u, controller.event_ring);
    mmio_write64(controller.bar, interrupter + 0x10u, controller.erst);
    controller.dma_configured = true;
    __asm__ volatile("mfence" ::: "memory");
    controller.event_dequeue = 0;
    controller.event_cycle = 1;
    mmio_write32(controller.bar, command_register, XHCI_USBCMD_RUN);
    if (!wait_register(controller.bar, status_register, XHCI_USBSTS_HCHALTED,
                       0, 1000000u)) goto fail;
    controller.ready = true;
    uint8_t slot_id;
    if (!aether_xhci_enable_slot(&slot_id) || !aether_xhci_disable_slot(slot_id))
        goto fail;
    return true;

fail:
    controller.ready = false;
    if (controller.dma_configured &&
        caps->operational_offset + 8u <= caps->bar_length) {
        mmio_write32(controller.bar, caps->operational_offset,
                     mmio_read32(controller.bar, caps->operational_offset) &
                         ~XHCI_USBCMD_RUN);
        if (!wait_register(controller.bar, caps->operational_offset + 4u,
                           XHCI_USBSTS_HCHALTED, XHCI_USBSTS_HCHALTED, 1000000u)) {
            /* Never return DMA memory while a controller might still own it. */
            controller.quarantined = true;
            return false;
        }
    }
    controller.dma_configured = false;
    release_dma_pages();
    return false;
}

bool aether_xhci_ready(void) {
    return controller.ready;
}

bool aether_xhci_poll_event(struct aether_xhci_event *out) {
    if (!controller.ready || !out) return false;
    if (controller.pending_count != 0) {
        *out = controller.pending[controller.pending_head];
        controller.pending_head = (uint16_t)((controller.pending_head + 1u) %
                                             XHCI_PENDING_EVENTS);
        --controller.pending_count;
        return true;
    }
    return read_event_ring(out);
}

static bool hid_event_slot(const struct aether_xhci_event *event, uint8_t *slot_id) {
    if (!event || !slot_id ||
        ((event->control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu) != XHCI_TRB_TRANSFER_EVENT)
        return false;
    uint8_t id = (uint8_t)(event->control >> XHCI_TRB_SLOT_SHIFT);
    if (id == 0 || id > controller.max_slots) return false;
    const struct xhci_device_slot *device = &controller.devices[id];
    uint64_t expected = device->hid_ring +
        (uint64_t)device->hid_wait_index * sizeof(struct xhci_trb);
    if (!device->active || !device->hid.endpoint_address ||
        !device->hid_transfer_pending || event->parameter != expected) return false;
    *slot_id = id;
    return true;
}

static bool slot_has_control_transfer(const struct aether_xhci_event *event) {
    if (!event ||
        ((event->control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu) != XHCI_TRB_TRANSFER_EVENT)
        return false;
    uint8_t id = (uint8_t)(event->control >> XHCI_TRB_SLOT_SHIFT);
    if (id == 0 || id > controller.max_slots) return false;
    const struct xhci_device_slot *device = &controller.devices[id];
    return device->active && (device->address_pending ||
                              device->enumeration != XHCI_ENUMERATION_IDLE);
}

static bool poll_pending_hid_event(struct aether_xhci_event *out, uint8_t *slot_id) {
    uint16_t scan = controller.pending_count;
    while (scan-- != 0) {
        struct aether_xhci_event event = controller.pending[controller.pending_head];
        controller.pending_head = (uint16_t)((controller.pending_head + 1u) %
                                             XHCI_PENDING_EVENTS);
        --controller.pending_count;
        if (hid_event_slot(&event, slot_id)) {
            *out = event;
            return true;
        }
        uint8_t event_type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t event_slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        /* Keep control completions for a slot that is still being enumerated. */
        if (slot_has_control_transfer(&event)) {
            (void)defer_event(&event);
            continue;
        }
        /* A stale transfer for a known slot must not occupy the bounded queue. */
        if (event_type == XHCI_TRB_TRANSFER_EVENT && event_slot != 0 &&
            event_slot <= controller.max_slots && controller.devices[event_slot].active)
            continue;
        (void)defer_event(&event);
    }
    return false;
}

bool aether_xhci_poll_hid_report(uint8_t *report, uint16_t capacity,
                                 uint16_t *length, uint8_t *protocol) {
    if (!controller.ready || !report || !length || !protocol)
        return false;
    struct aether_xhci_event event;
    uint8_t slot_id = 0;
    if (!poll_pending_hid_event(&event, &slot_id)) {
        if (!read_event_ring(&event)) return false;
        if (!hid_event_slot(&event, &slot_id)) {
            uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
            uint8_t event_slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
            if (slot_has_control_transfer(&event) ||
                type != XHCI_TRB_TRANSFER_EVENT || event_slot == 0 ||
                event_slot > controller.max_slots || !controller.devices[event_slot].active)
                (void)defer_event(&event);
            return false;
        }
    }
    struct xhci_device_slot *device = &controller.devices[slot_id];
    device->hid_transfer_pending = false;
    uint8_t completion = (uint8_t)(event.status >> 24);
    ++device->hid_completion_count;
    device->hid_last_completion = completion;
    controller.last_hid_completion = completion;
    uint32_t residual = event.status & 0x00ffffffu;
    uint16_t actual = 0;
    bool valid_report = (completion == 1u || completion == 13u) &&
                        residual <= device->hid.max_packet_size;
    if (valid_report) {
        actual = (uint16_t)(device->hid.max_packet_size - residual);
        if (actual <= capacity) {
            const uint8_t *source = (const uint8_t *)(uintptr_t)device->hid_report;
            for (uint16_t i = 0; i < actual; ++i) report[i] = source[i];
            *length = actual;
            *protocol = device->hid.protocol;
        } else valid_report = false;
    }
    bool rearmed = device->connected && post_hid_interrupt_in(device);
    return valid_report && rearmed;
}

static bool take_command_completion(uint64_t expected_trb, uint8_t expected_slot,
                                    bool match_slot,
                                    struct aether_xhci_event *completion,
                                    bool *event_ring_checked) {
    if (!completion) return false;
    uint16_t scan = controller.pending_count;
    while (scan-- != 0) {
        struct aether_xhci_event event = controller.pending[controller.pending_head];
        controller.pending_head = (uint16_t)((controller.pending_head + 1u) %
                                             XHCI_PENDING_EVENTS);
        --controller.pending_count;
        uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        if (type == XHCI_TRB_COMMAND_COMPLETION_EVENT &&
            (!match_slot || slot == expected_slot) && event.parameter == expected_trb) {
            *completion = event;
            return true;
        }
        (void)defer_event(&event);
    }
    if (!event_ring_checked || *event_ring_checked) return false;
    struct aether_xhci_event event;
    *event_ring_checked = true;
    if (!read_event_ring(&event)) return false;
    uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
    uint8_t slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
    if (type == XHCI_TRB_COMMAND_COMPLETION_EVENT &&
        (!match_slot || slot == expected_slot) && event.parameter == expected_trb) {
        *completion = event;
        return true;
    }
    (void)defer_event(&event);
    return false;
}

static bool take_disable_completion(struct xhci_device_slot *device,
                                    struct aether_xhci_event *completion,
                                    bool *event_ring_checked) {
    return device && device->disable_pending &&
           take_command_completion(device->disable_trb, device->slot_id, true,
                                   completion, event_ring_checked);
}

static bool take_transfer_completion(uint8_t slot_id, uint64_t expected_trb,
                                     struct aether_xhci_event *completion,
                                     bool *event_ring_checked) {
    if (!completion || slot_id == 0) return false;
    uint16_t scan = controller.pending_count;
    while (scan-- != 0) {
        struct aether_xhci_event event = controller.pending[controller.pending_head];
        controller.pending_head = (uint16_t)((controller.pending_head + 1u) %
                                             XHCI_PENDING_EVENTS);
        --controller.pending_count;
        uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        if (type == XHCI_TRB_TRANSFER_EVENT && slot == slot_id &&
            event.parameter == expected_trb) {
            *completion = event;
            return true;
        }
        (void)defer_event(&event);
    }
    if (!event_ring_checked || *event_ring_checked) return false;
    struct aether_xhci_event event;
    *event_ring_checked = true;
    if (!read_event_ring(&event)) return false;
    uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
    uint8_t slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
    if (type == XHCI_TRB_TRANSFER_EVENT && slot == slot_id &&
        event.parameter == expected_trb) {
        *completion = event;
        return true;
    }
    (void)defer_event(&event);
    return false;
}

static void discard_slot_events(uint8_t slot_id) {
    uint16_t scan = controller.pending_count;
    while (scan-- != 0) {
        struct aether_xhci_event event = controller.pending[controller.pending_head];
        controller.pending_head = (uint16_t)((controller.pending_head + 1u) %
                                             XHCI_PENDING_EVENTS);
        --controller.pending_count;
        uint8_t type = (uint8_t)((event.control >> XHCI_TRB_TYPE_SHIFT) & 0x3fu);
        uint8_t event_slot = (uint8_t)(event.control >> XHCI_TRB_SLOT_SHIFT);
        if (event_slot == slot_id && (type == XHCI_TRB_TRANSFER_EVENT ||
                                      type == XHCI_TRB_COMMAND_COMPLETION_EVENT))
            continue;
        (void)defer_event(&event);
    }
}

static enum aether_xhci_device_event finish_hotplug_enumeration(
    struct xhci_device_slot *device, uint8_t *slot_id, uint8_t *port,
    uint8_t *speed_out, bool hid_ready) {
    device->enumeration = XHCI_ENUMERATION_IDLE;
    if (hid_ready && post_hid_interrupt_in(device)) {
        *slot_id = device->slot_id;
        *port = device->port;
        *speed_out = device->speed;
        return AETHER_XHCI_DEVICE_EVENT_HID_READY;
    }
    *slot_id = device->slot_id;
    *port = device->port;
    *speed_out = device->speed;
    return AETHER_XHCI_DEVICE_EVENT_ENUMERATED;
}

static enum aether_xhci_device_event fail_hotplug_enumeration(
    struct xhci_device_slot *device, uint8_t *slot_id, uint8_t *port,
    uint8_t *speed_out) {
    device->enumeration = XHCI_ENUMERATION_IDLE;
    device->cleanup_needed = true;
    *slot_id = device->slot_id;
    *port = device->port;
    *speed_out = device->speed;
    return AETHER_XHCI_DEVICE_EVENT_ENUMERATION_FAILED;
}

static enum aether_xhci_device_event advance_hotplug_enumeration(
    struct xhci_device_slot *device, bool *event_ring_checked,
    uint8_t *slot_id, uint8_t *port, uint8_t *speed_out) {
    if (!device || !event_ring_checked || !slot_id || !port || !speed_out)
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    switch (device->enumeration) {
    case XHCI_ENUMERATION_DEVICE_DESCRIPTOR_POST: {
        uint64_t setup = UINT64_C(0x80) | (UINT64_C(6) << 8) |
                         (UINT64_C(0x0100) << 16) | (UINT64_C(18) << 48);
        device->enumeration_length = 18u;
        if (post_control_in_async(device, setup, device->enumeration_length,
                                  &device->enumeration_trb))
            device->enumeration = XHCI_ENUMERATION_DEVICE_DESCRIPTOR_WAIT;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_DEVICE_DESCRIPTOR_WAIT: {
        struct aether_xhci_event completion;
        if (!take_transfer_completion(device->slot_id, device->enumeration_trb,
                                      &completion, event_ring_checked))
            return AETHER_XHCI_DEVICE_EVENT_NONE;
        uint32_t residual = completion.status & 0x00ffffffu;
        if (((completion.status >> 24) & 0xffu) != 1u ||
            residual > device->enumeration_length ||
            device->enumeration_length - residual != 18u)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        const uint8_t *descriptor = (const uint8_t *)(uintptr_t)device->descriptor_buffer;
        uint8_t ep0_descriptor = device->speed == 4u ? 9u :
                                 (uint8_t)device->ep0_max_packet;
        if (descriptor[0] < 18u || descriptor[1] != 1u ||
            !valid_ep0_packet_size(device->speed, descriptor[7]) ||
            descriptor[7] != ep0_descriptor)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        device->vendor_id = (uint16_t)(descriptor[8] |
                                      (uint16_t)descriptor[9] << 8);
        device->product_id = (uint16_t)(descriptor[10] |
                                       (uint16_t)descriptor[11] << 8);
        device->enumeration = XHCI_ENUMERATION_CONFIG_DESCRIPTOR_POST;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_CONFIG_DESCRIPTOR_POST: {
        uint64_t setup = UINT64_C(0x80) | (UINT64_C(6) << 8) |
                         (UINT64_C(0x0200) << 16) | (UINT64_C(512) << 48);
        device->enumeration_length = 512u;
        if (post_control_in_async(device, setup, device->enumeration_length,
                                  &device->enumeration_trb))
            device->enumeration = XHCI_ENUMERATION_CONFIG_DESCRIPTOR_WAIT;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_CONFIG_DESCRIPTOR_WAIT: {
        struct aether_xhci_event completion;
        if (!take_transfer_completion(device->slot_id, device->enumeration_trb,
                                      &completion, event_ring_checked))
            return AETHER_XHCI_DEVICE_EVENT_NONE;
        uint32_t residual = completion.status & 0x00ffffffu;
        if (((completion.status >> 24) & 0xffu) != 1u ||
            residual > device->enumeration_length)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        uint16_t actual = (uint16_t)(device->enumeration_length - residual);
        if (!aether_xhci_find_boot_hid(
                (const uint8_t *)(uintptr_t)device->descriptor_buffer, actual,
                &device->hid))
            return finish_hotplug_enumeration(device, slot_id, port, speed_out, false);
        device->enumeration = XHCI_ENUMERATION_CONFIGURE_ENDPOINT_POST;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_CONFIGURE_ENDPOINT_POST:
        if (!prepare_boot_hid_endpoint_context(
                device->input_context, device->output_context, device->hid_ring,
                device->speed, &device->hid))
            return finish_hotplug_enumeration(device, slot_id, port, speed_out, false);
        if (post_command(XHCI_TRB_CONFIGURE_ENDPOINT, device->slot_id,
                         device->input_context, 0, &device->enumeration_trb))
            device->enumeration = XHCI_ENUMERATION_CONFIGURE_ENDPOINT_WAIT;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    case XHCI_ENUMERATION_CONFIGURE_ENDPOINT_WAIT: {
        struct aether_xhci_event completion;
        if (!take_command_completion(device->enumeration_trb, device->slot_id, true,
                                     &completion, event_ring_checked))
            return AETHER_XHCI_DEVICE_EVENT_NONE;
        if (((completion.status >> 24) & 0xffu) != 1u)
            return finish_hotplug_enumeration(device, slot_id, port, speed_out, false);
        device->enumeration = XHCI_ENUMERATION_SET_CONFIGURATION_POST;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_SET_CONFIGURATION_POST: {
        uint64_t setup = UINT64_C(0x0900) |
                         ((uint64_t)device->hid.configuration_value << 16);
        if (!device->hid.configuration_value)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        if (post_control_out_async(device, setup, &device->enumeration_trb))
            device->enumeration = XHCI_ENUMERATION_SET_CONFIGURATION_WAIT;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_SET_CONFIGURATION_WAIT: {
        struct aether_xhci_event completion;
        if (!take_transfer_completion(device->slot_id, device->enumeration_trb,
                                      &completion, event_ring_checked))
            return AETHER_XHCI_DEVICE_EVENT_NONE;
        if (((completion.status >> 24) & 0xffu) != 1u)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        device->enumeration = XHCI_ENUMERATION_SET_PROTOCOL_POST;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_SET_PROTOCOL_POST: {
        uint64_t setup = UINT64_C(0x0b21) |
                         ((uint64_t)device->hid.interface_number << 32);
        if (post_control_out_async(device, setup, &device->enumeration_trb))
            device->enumeration = XHCI_ENUMERATION_SET_PROTOCOL_WAIT;
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
    case XHCI_ENUMERATION_SET_PROTOCOL_WAIT: {
        struct aether_xhci_event completion;
        if (!take_transfer_completion(device->slot_id, device->enumeration_trb,
                                      &completion, event_ring_checked))
            return AETHER_XHCI_DEVICE_EVENT_NONE;
        if (((completion.status >> 24) & 0xffu) != 1u)
            return fail_hotplug_enumeration(device, slot_id, port, speed_out);
        return finish_hotplug_enumeration(device, slot_id, port, speed_out, true);
    }
    case XHCI_ENUMERATION_IDLE:
    default:
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    }
}

enum aether_xhci_device_event aether_xhci_poll_device_event(uint8_t *slot_id,
                                                             uint8_t *port,
                                                             uint8_t *speed_out) {
    if (!controller.ready || !slot_id || !port || !speed_out)
        return AETHER_XHCI_DEVICE_EVENT_NONE;
    *speed_out = 0;
    bool event_ring_checked = false;
    for (uint16_t id = 1; id <= controller.max_slots; ++id) {
        struct xhci_device_slot *device = &controller.devices[id];
        if (!device->active) continue;
        if (device->address_pending) {
            struct aether_xhci_event completion;
            if (take_command_completion(device->address_trb, device->slot_id, true,
                                        &completion, &event_ring_checked)) {
                device->address_pending = false;
                uint32_t *output_slot =
                    (uint32_t *)(uintptr_t)device->output_context;
                if (((completion.status >> 24) & 0xffu) == 1u &&
                    ((output_slot[3] >> 27) & 0x1fu) == 2u) {
                    if (!device->address_reported) {
                        device->address_reported = true;
                        device->enumeration =
                            XHCI_ENUMERATION_DEVICE_DESCRIPTOR_POST;
                        *slot_id = (uint8_t)id;
                        *port = device->port;
                        *speed_out = device->speed;
                        return AETHER_XHCI_DEVICE_EVENT_DEVICE_ADDRESSED;
                    }
                } else {
                    device->cleanup_needed = true;
                    *slot_id = (uint8_t)id;
                    *port = device->port;
                    *speed_out = device->speed;
                    return AETHER_XHCI_DEVICE_EVENT_ADDRESS_FAILED;
                }
            }
        }
        if (device->enumeration != XHCI_ENUMERATION_IDLE) {
            enum aether_xhci_device_event enumeration_event =
                advance_hotplug_enumeration(device, &event_ring_checked,
                                             slot_id, port, speed_out);
            if (enumeration_event != AETHER_XHCI_DEVICE_EVENT_NONE)
                return enumeration_event;
        }
        if (device->cleanup_needed && !device->disable_pending) {
            if (post_command(XHCI_TRB_DISABLE_SLOT, (uint8_t)id, 0, 0,
                             &device->disable_trb)) {
                device->cleanup_needed = false;
                device->disable_pending = true;
            }
        }
        if (device->disable_pending) {
            struct aether_xhci_event completion;
            if (take_disable_completion(device, &completion, &event_ring_checked)) {
                device->disable_pending = false;
                if (((completion.status >> 24) & 0xffu) == 1u) {
                    device->disable_completed = true;
                    ((uint64_t *)(uintptr_t)controller.dcbaa)[id] = 0;
                } else device->disable_failed = true;
            }
        }
        if (device->disable_failed) {
            if (!device->disable_failure_reported) {
                device->disable_failure_reported = true;
                *slot_id = (uint8_t)id;
                *port = device->port;
                return AETHER_XHCI_DEVICE_EVENT_DISABLE_FAILED;
            }
            continue;
        }
        if (device->disable_completed) {
            if (!release_device_dma(device)) continue;
            *slot_id = (uint8_t)id;
            *port = device->port;
            discard_slot_events((uint8_t)id);
            controller.occupied_ports[device->port] = false;
            controller.devices[id] = (struct xhci_device_slot){0};
            return AETHER_XHCI_DEVICE_EVENT_SLOT_RELEASED;
        }
        if (device->disable_pending || device->port == 0 ||
            device->port > controller.max_ports) continue;
        uint32_t status = mmio_read32(controller.bar,
            controller.ports_offset + ((uint32_t)device->port - 1u) * 0x10u);
        if (device->connected && (status & XHCI_PORTSC_CONNECTED) != 0) continue;
        bool first_observation = device->connected;
        device->connected = false;
        device->hid_transfer_pending = false;
        if (!device->disable_failed &&
            post_command(XHCI_TRB_DISABLE_SLOT, (uint8_t)id, 0, 0,
                         &device->disable_trb))
            device->disable_pending = true;
        if (first_observation) {
            *slot_id = (uint8_t)id;
            *port = device->port;
            return AETHER_XHCI_DEVICE_EVENT_DISCONNECTED;
        }
    }
    for (uint16_t port_id = 1; port_id <= controller.max_ports; ++port_id) {
        struct xhci_hotplug_port *hotplug = &controller.hotplug_ports[port_id];
        if (controller.occupied_ports[port_id]) continue;
        uint32_t offset = controller.ports_offset + (port_id - 1u) * 0x10u;
        uint32_t status = mmio_read32(controller.bar, offset);
        if (hotplug->enable_pending) {
            struct aether_xhci_event completion;
            if (!take_command_completion(hotplug->enable_trb, 0, false,
                                         &completion, &event_ring_checked))
                continue;
            hotplug->enable_pending = false;
            uint8_t enabled_slot = (uint8_t)(completion.control >> XHCI_TRB_SLOT_SHIFT);
            if (((completion.status >> 24) & 0xffu) != 1u || enabled_slot == 0 ||
                enabled_slot > controller.max_slots ||
                controller.devices[enabled_slot].active) {
                *slot_id = enabled_slot;
                *port = (uint8_t)port_id;
                *speed_out = hotplug->speed;
                return AETHER_XHCI_DEVICE_EVENT_ENABLE_FAILED;
            }
            bool address_pending = prepare_hotplug_slot((uint8_t)port_id,
                                                        hotplug->speed,
                                                        enabled_slot);
            *slot_id = enabled_slot;
            *port = (uint8_t)port_id;
            *speed_out = hotplug->speed;
            return address_pending ? AETHER_XHCI_DEVICE_EVENT_SLOT_ENABLED :
                                     AETHER_XHCI_DEVICE_EVENT_ADDRESS_FAILED;
        }
        if (!(status & XHCI_PORTSC_CONNECTED)) {
            hotplug->reset_pending = false;
            hotplug->reset_reported = false;
            hotplug->enable_needed = false;
            continue;
        }
        if (hotplug->reset_pending) {
            if (status & XHCI_PORTSC_RESET) continue;
            if (!(status & XHCI_PORTSC_RESET_CHANGE) ||
                !(status & XHCI_PORTSC_ENABLED)) {
                hotplug->reset_pending = false;
                continue;
            }
            uint8_t speed = (uint8_t)((status & XHCI_PORTSC_SPEED_MASK) >> 10);
            if (speed == 0) {
                hotplug->reset_pending = false;
                continue;
            }
            mmio_write32(controller.bar, offset,
                         portsc_writable_state(status) | XHCI_PORTSC_RESET_CHANGE);
            hotplug->reset_pending = false;
            hotplug->reset_reported = true;
            hotplug->enable_needed = true;
            hotplug->speed = speed;
            *slot_id = 0;
            *port = (uint8_t)port_id;
            *speed_out = speed;
            return AETHER_XHCI_DEVICE_EVENT_PORT_RESET_READY;
        }
        if (hotplug->enable_needed) {
            if (post_command(XHCI_TRB_ENABLE_SLOT, 0, 0, 0,
                             &hotplug->enable_trb)) {
                hotplug->enable_needed = false;
                hotplug->enable_pending = true;
            }
            continue;
        }
        if (hotplug->reset_reported) continue;
        if (begin_hotplug_port_reset((uint8_t)port_id))
            hotplug->reset_pending = true;
    }
    return AETHER_XHCI_DEVICE_EVENT_NONE;
}

uint32_t aether_xhci_hid_completion_count(void) {
    uint32_t total = 0;
    for (uint16_t slot = 1; slot <= controller.max_slots; ++slot)
        total += controller.devices[slot].hid_completion_count;
    return total;
}

uint8_t aether_xhci_hid_last_completion(void) {
    return controller.last_hid_completion;
}

uint8_t aether_xhci_hid_endpoint_state(void) {
    if (!controller.ready) return 0xffu;
    for (uint16_t slot = 1; slot <= controller.max_slots; ++slot) {
        const struct xhci_device_slot *device = &controller.devices[slot];
        if (!device->active || !device->hid.endpoint_address || !device->output_context)
            continue;
        uint8_t endpoint_number = device->hid.endpoint_address & 0x0fu;
        uint8_t dci = (uint8_t)(endpoint_number * 2u + 1u);
        volatile uint32_t *endpoint = (volatile uint32_t *)(uintptr_t)(
            device->output_context + (uint64_t)dci * controller.context_size);
        return (uint8_t)(endpoint[0] & 7u);
    }
    return 0xffu;
}

uint64_t aether_xhci_hid_endpoint_dequeue(void) {
    if (!controller.ready) return 0;
    for (uint16_t slot = 1; slot <= controller.max_slots; ++slot) {
        const struct xhci_device_slot *device = &controller.devices[slot];
        if (!device->active || !device->hid.endpoint_address || !device->output_context)
            continue;
        uint8_t endpoint_number = device->hid.endpoint_address & 0x0fu;
        uint8_t dci = (uint8_t)(endpoint_number * 2u + 1u);
        volatile uint32_t *endpoint = (volatile uint32_t *)(uintptr_t)(
            device->output_context + (uint64_t)dci * controller.context_size);
        return ((uint64_t)endpoint[3] << 32) |
               (endpoint[2] & ~UINT32_C(0x0f));
    }
    return 0;
}

static uint32_t get32(const uint8_t *p, uint64_t offset) {
    return *(const volatile uint32_t *)(const void *)(p + offset);
}

static bool range(uint64_t length, uint64_t offset, uint64_t bytes) {
    return offset <= length && bytes <= length - offset;
}

bool aether_xhci_parse_capabilities(const uint8_t *bar, uint64_t length,
                                    struct aether_xhci_capabilities *out) {
    if (!bar || !out || ((uintptr_t)bar & 3u) || !range(length, 0, 0x20u)) return false;

    uint32_t capability = get32(bar, 0);
    uint8_t cap_length = (uint8_t)capability;
    uint16_t version = (uint16_t)(capability >> 16);
    uint32_t structural = get32(bar, 4);
    uint32_t doorbell = get32(bar, 0x14) & ~UINT32_C(3);
    uint32_t runtime = get32(bar, 0x18) & ~UINT32_C(0x1f);
    uint8_t max_slots = (uint8_t)structural;
    uint16_t max_interrupters = (uint16_t)((structural >> 8) & 0x7ffu);
    uint8_t max_ports = (uint8_t)(structural >> 24);
    uint64_t doorbell_bytes = ((uint64_t)max_slots + 1u) * 4u;
    uint64_t operational_end = (uint64_t)cap_length + 0x20u;
    uint64_t runtime_end = (uint64_t)runtime + 0x40u;
    uint64_t doorbell_end = (uint64_t)doorbell + doorbell_bytes;
    uint64_t ports_offset = (uint64_t)cap_length + 0x400u;
    uint64_t ports_bytes = (uint64_t)max_ports * 0x10u;

    *out = (struct aether_xhci_capabilities) {
        .version = version,
        .max_slots = max_slots,
        .max_ports = max_ports,
        .max_interrupters = max_interrupters,
        .operational_offset = cap_length,
        .runtime_offset = runtime,
        .doorbell_offset = doorbell,
        .ports_offset = (uint32_t)ports_offset,
    };

    if (cap_length < 0x20u || (cap_length & 3u) || version < 0x0095u ||
        !max_slots || !max_interrupters || !max_ports ||
        !range(length, cap_length, 0x20u) ||
        doorbell < operational_end || !range(length, doorbell, doorbell_bytes) ||
        runtime < operational_end || !range(length, runtime, 0x40u) ||
        ports_offset > UINT32_MAX || !range(length, ports_offset, ports_bytes) ||
        (doorbell < ports_offset + ports_bytes && ports_offset < doorbell_end) ||
        (runtime < ports_offset + ports_bytes && ports_offset < runtime_end) ||
        (doorbell < runtime_end && runtime < doorbell_end)) return false;

    return true;
}

bool aether_xhci_read_port(const volatile uint8_t *bar, uint64_t length,
                           const struct aether_xhci_capabilities *caps,
                           uint8_t port, struct aether_xhci_port_status *out) {
    if (!bar || !caps || !out || port == 0 || port > caps->max_ports ||
        ((uintptr_t)bar & 3u)) return false;
    uint64_t offset = (uint64_t)caps->ports_offset + ((uint64_t)port - 1u) * 0x10u;
    if (!range(length, offset, sizeof(uint32_t))) return false;
    uint32_t value = *(const volatile uint32_t *)(const void *)(bar + offset);
    *out = (struct aether_xhci_port_status) {
        .raw = value,
        .connected = (value & 1u) != 0,
        .enabled = (value & 2u) != 0,
        .overcurrent = (value & 8u) != 0,
        .speed = (uint8_t)((value >> 10) & 0x0fu),
    };
    return true;
}

enum aether_xhci_probe_result aether_xhci_probe(
    struct aether_xhci_capabilities *out) {
    if (!out) return AETHER_XHCI_INVALID;
    *out = (struct aether_xhci_capabilities){0};
    uint32_t count = aether_pci_scan();
    for (uint32_t i = 0; i < count; ++i) {
        struct aether_pci_device dev;
        if (!aether_pci_get(i, &dev)) return AETHER_XHCI_INVALID;
        if (dev.class_code != PCI_CLASS_SERIAL_BUS || dev.subclass != PCI_SUBCLASS_USB ||
            dev.programming_interface != PCI_USB_XHCI) continue;

        uint64_t base, length;
        uintptr_t mapped;
        if (!aether_pci_memory_bar(&dev, 0, &base, &length)) return AETHER_XHCI_INVALID;
        out->bar_base = base;
        out->bar_length = length;
        out->pci_device = dev;
        uint32_t command;
        uint32_t enabled;
        if (!aether_pci_read_config32(&dev, 4, &command) ||
            !aether_pci_write_config16(&dev, 4, (uint16_t)command | 2u) ||
            !aether_pci_read_config32(&dev, 4, &enabled) || !(enabled & 2u))
            return AETHER_XHCI_INVALID;
        if (length < 0x60u || !aether_vm_map_mmio(base, length, &mapped))
            return AETHER_XHCI_INVALID;
        if (!aether_xhci_parse_capabilities((const uint8_t *)mapped, length, out)) {
            out->bar_base = base;
            out->bar_length = length;
            return AETHER_XHCI_INVALID;
        }
        out->bar_base = base;
        out->bar_length = length;
        out->mapped_address = mapped;
        out->pci_device = dev;
        return AETHER_XHCI_FOUND;
    }
    return AETHER_XHCI_ABSENT;
}
