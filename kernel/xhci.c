#include "xhci.h"
#include "vm.h"

#define PCI_CLASS_SERIAL_BUS 0x0cu
#define PCI_SUBCLASS_USB 0x03u
#define PCI_USB_XHCI 0x30u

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
        return AETHER_XHCI_FOUND;
    }
    return AETHER_XHCI_ABSENT;
}
