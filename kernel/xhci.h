#ifndef AETHER_KERNEL_XHCI_H
#define AETHER_KERNEL_XHCI_H

#include "pci.h"
#include <stdbool.h>
#include <stdint.h>

enum aether_xhci_probe_result {
    AETHER_XHCI_ABSENT,
    AETHER_XHCI_INVALID,
    AETHER_XHCI_FOUND
};

struct aether_xhci_capabilities {
    uint16_t version;
    uint8_t max_slots, max_ports;
    uint16_t max_interrupters;
    uint32_t operational_offset, runtime_offset, doorbell_offset;
    uint64_t bar_base, bar_length;
};

/* Parse read-only xHCI capability registers from a bounded mapped BAR. */
bool aether_xhci_parse_capabilities(const uint8_t *bar, uint64_t length,
                                    struct aether_xhci_capabilities *out);

/* Locate the first PCI xHCI controller and inspect its capability registers. */
enum aether_xhci_probe_result aether_xhci_probe(
    struct aether_xhci_capabilities *out);

#endif
