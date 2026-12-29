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

struct aether_xhci_hid_interface {
    uint8_t configuration_value;
    uint8_t interface_number;
    uint8_t protocol; /* 1: boot keyboard, 2: boot mouse */
    uint8_t endpoint_address;
    uint16_t max_packet_size;
    uint8_t interval;
};

struct aether_xhci_device {
    uint8_t slot_id, port, speed;
    uint16_t ep0_max_packet;
    uint16_t vendor_id, product_id;
    uint8_t descriptor_bytes;
    bool has_boot_hid;
    /* 0: no boot HID; 1: Configure Endpoint failed; 2: SET_CONFIGURATION
       failed; 3: SET_PROTOCOL failed; 4: ready; 20+: transfer completion code. */
    uint8_t hid_setup_stage;
    struct aether_xhci_hid_interface hid;
};

enum aether_xhci_device_event {
    AETHER_XHCI_DEVICE_EVENT_NONE,
    AETHER_XHCI_DEVICE_EVENT_DISCONNECTED,
    AETHER_XHCI_DEVICE_EVENT_SLOT_RELEASED,
    AETHER_XHCI_DEVICE_EVENT_DISABLE_FAILED,
    AETHER_XHCI_DEVICE_EVENT_PORT_RESET_READY,
    AETHER_XHCI_DEVICE_EVENT_SLOT_ENABLED,
    AETHER_XHCI_DEVICE_EVENT_ENABLE_FAILED,
    AETHER_XHCI_DEVICE_EVENT_DEVICE_ADDRESSED,
    AETHER_XHCI_DEVICE_EVENT_ADDRESS_FAILED,
    AETHER_XHCI_DEVICE_EVENT_ENUMERATED,
    AETHER_XHCI_DEVICE_EVENT_HID_READY,
    AETHER_XHCI_DEVICE_EVENT_ENUMERATION_FAILED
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
/* Enable primary-interrupter MSI-X after the BSP local APIC and IDT are ready.
   A false result leaves the event ring in timer-polled fallback mode. */
bool aether_xhci_enable_interrupts(uint8_t destination, uint8_t vector);
/* Top half: copy available event TRBs into the bounded software queue. */
bool aether_xhci_handle_interrupt(void);
bool aether_xhci_poll_event(struct aether_xhci_event *out);
/* Return one completed boot-HID interrupt-IN report without blocking. */
bool aether_xhci_poll_hid_report(uint8_t *report, uint16_t capacity,
                                 uint16_t *length, uint8_t *protocol);
/* Poll root-port removal and asynchronous Disable Slot completion. */
enum aether_xhci_device_event aether_xhci_poll_device_event(uint8_t *slot_id,
                                                            uint8_t *port,
                                                            uint8_t *speed);
uint32_t aether_xhci_hid_completion_count(void);
uint8_t aether_xhci_hid_last_completion(void);
uint8_t aether_xhci_hid_endpoint_state(void);
uint64_t aether_xhci_hid_endpoint_dequeue(void);
bool aether_xhci_enable_slot(uint8_t *slot_id);
bool aether_xhci_disable_slot(uint8_t slot_id);

/* Reset one connected root port, address its device in an independent slot,
   and fetch its USB device descriptor over endpoint zero. The slot remains
   active alongside previously enumerated devices. */
bool aether_xhci_enumerate_port(const struct aether_xhci_capabilities *caps,
                                uint8_t port,
                                struct aether_xhci_device *device);

/* Find the first alternate-setting-zero boot keyboard or mouse interrupt-IN
   endpoint in one bounded USB configuration descriptor. */
bool aether_xhci_find_boot_hid(const uint8_t *descriptor, uint16_t length,
                               struct aether_xhci_hid_interface *interface);
/* Translate USB interrupt bInterval to the xHCI Endpoint Context field. */
bool aether_xhci_encode_interrupt_interval(uint8_t speed, uint8_t b_interval,
                                           uint8_t *interval_field);
/* Validate a parsed boot-HID endpoint for its negotiated xHCI speed and
   return its Device Context Index and encoded polling interval. */
bool aether_xhci_hid_endpoint_parameters(
    uint8_t speed, const struct aether_xhci_hid_interface *hid,
    uint8_t *device_context_index, uint8_t *interval_field);

/* Read one root-port status register (one-based), without acknowledging changes. */
bool aether_xhci_read_port(const volatile uint8_t *bar, uint64_t length,
                           const struct aether_xhci_capabilities *caps,
                           uint8_t port, struct aether_xhci_port_status *out);

#endif
