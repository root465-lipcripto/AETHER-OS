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
#define XHCI_TRB_COMMAND_COMPLETION_EVENT 33u
#define XHCI_PENDING_EVENTS 32u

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

static struct {
    bool ready, quarantined, dma_configured;
    uintptr_t bar;
    uint32_t runtime_offset, doorbell_offset;
    uint8_t max_slots;
    uint64_t pages[XHCI_MAX_OWNED_PAGES];
    uint32_t page_count;
    uint64_t dcbaa, command_ring, event_ring, erst, scratchpad_array;
    uint16_t event_dequeue, command_enqueue;
    uint8_t event_cycle, command_cycle, command_link_cycle;
    struct aether_xhci_event pending[XHCI_PENDING_EVENTS];
    uint8_t pending_head, pending_count;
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
    uint32_t index = (controller.pending_head + controller.pending_count) %
                     XHCI_PENDING_EVENTS;
    controller.pending[index] = *event;
    ++controller.pending_count;
    return true;
}

static bool submit_command(uint8_t type, uint8_t slot_id,
                           struct aether_xhci_event *completion) {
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
    command->parameter = 0;
    command->status = 0;
    command->control = ((uint32_t)type << 10) | ((uint32_t)slot_id << 24) |
                       controller.command_cycle;
    __asm__ volatile("mfence" ::: "memory");
    if (++controller.command_enqueue == XHCI_RING_TRBS - 1u) {
        controller.command_enqueue = 0;
        controller.command_cycle ^= 1u;
    }
    mmio_write32(controller.bar, controller.doorbell_offset, 0u);
    uint64_t expected_pointer = controller.command_ring +
                                (uint64_t)index * sizeof(struct xhci_trb);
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
    if (!submit_command(XHCI_TRB_ENABLE_SLOT, 0, &completion)) return false;
    uint8_t slot = (uint8_t)(completion.control >> 24);
    if (slot == 0 || slot > controller.max_slots) return false;
    *slot_id = slot;
    return true;
}

bool aether_xhci_disable_slot(uint8_t slot_id) {
    if (slot_id == 0 || slot_id > controller.max_slots) return false;
    return submit_command(XHCI_TRB_DISABLE_SLOT, slot_id, 0);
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
    controller.runtime_offset = caps->runtime_offset;
    controller.doorbell_offset = caps->doorbell_offset;
    controller.max_slots = caps->max_slots;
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
        controller.pending_head = (uint8_t)((controller.pending_head + 1u) %
                                            XHCI_PENDING_EVENTS);
        --controller.pending_count;
        return true;
    }
    return read_event_ring(out);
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
