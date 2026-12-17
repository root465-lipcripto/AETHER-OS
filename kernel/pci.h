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

/* Reads PCI configuration space through legacy mechanism #1. */
uint32_t aether_pci_scan(void);
uint32_t aether_pci_count(void);
bool aether_pci_get(uint32_t index, struct aether_pci_device *device_out);
bool aether_pci_scan_truncated(void);
bool aether_pci_read_config32(const struct aether_pci_device *device,
                              uint8_t offset, uint32_t *value_out);
bool aether_pci_write_config16(const struct aether_pci_device *device,
                               uint8_t offset, uint16_t value);
bool aether_pci_write_config32(const struct aether_pci_device *device,
                               uint8_t offset, uint32_t value);
/* Probe a memory BAR while decoding is disabled. Restore the original BAR
   and command register before returning. Call before starting the device. */
bool aether_pci_memory_bar(const struct aether_pci_device *device, unsigned index,
                            uint64_t *base, uint64_t *size);

#endif
