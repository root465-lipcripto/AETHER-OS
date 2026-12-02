#ifndef AETHER_KERNEL_PCI_H
#define AETHER_KERNEL_PCI_H

#include <stdbool.h>
#include <stdint.h>

#define AETHER_PCI_DEVICE_MAX 128u

struct aether_pci_device {
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint8_t header_type;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t programming_interface;
    uint8_t revision;
};

/* Reads PCI configuration space through legacy mechanism #1; never writes it. */
uint32_t aether_pci_scan(void);
uint32_t aether_pci_count(void);
bool aether_pci_get(uint32_t index, struct aether_pci_device *device_out);
bool aether_pci_scan_truncated(void);

#endif
