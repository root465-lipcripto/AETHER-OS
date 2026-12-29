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
    uint32_t ports_offset;
    uint64_t bar_base, bar_length;
    uintptr_t mapped_address;
    struct aether_pci_device pci_device;
};

struct aether_xhci_event {
    uint64_t parameter;
    uint32_t status, control;
};

struct aether_xhci_port_status {
    uint32_t raw;
    uint8_t speed;
    bool connected, enabled, overcurrent;
};

struct aether_xhci_device {
    uint8_t slot_id, port, speed;
    uint16_t ep0_max_packet;
    uint16_t vendor_id, product_id;
    uint8_t descriptor_bytes;
};

/* Parse read-only xHCI capability registers from a bounded mapped BAR. */
bool aether_xhci_parse_capabilities(const uint8_t *bar, uint64_t length,
                                    struct aether_xhci_capabilities *out);

/* Locate the first PCI xHCI controller and inspect its capability registers. */
enum aether_xhci_probe_result aether_xhci_probe(
    struct aether_xhci_capabilities *out);

/* Take controller ownership, install bounded DMA rings, and start the xHC.
   Event processing is polling based until an interrupt route is configured. */
bool aether_xhci_initialize(const struct aether_xhci_capabilities *caps);
bool aether_xhci_ready(void);
bool aether_xhci_poll_event(struct aether_xhci_event *out);
bool aether_xhci_enable_slot(uint8_t *slot_id);
bool aether_xhci_disable_slot(uint8_t slot_id);

/* Reset one connected root port, address its device, and fetch its USB device
   descriptor over endpoint zero. The addressed slot remains available. */
bool aether_xhci_enumerate_port(const struct aether_xhci_capabilities *caps,
                                uint8_t port,
                                struct aether_xhci_device *device);

/* Read one root-port status register (one-based), without acknowledging changes. */
bool aether_xhci_read_port(const volatile uint8_t *bar, uint64_t length,
                           const struct aether_xhci_capabilities *caps,
                           uint8_t port, struct aether_xhci_port_status *out);

#endif
