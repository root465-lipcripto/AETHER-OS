#ifndef AETHER_VIRTIO_PCI_H
#define AETHER_VIRTIO_PCI_H
#include "pci.h"
#include <stdbool.h>
#include <stdint.h>

enum aether_virtio_pci_result {
    AETHER_VIRTIO_PCI_ABSENT, AETHER_VIRTIO_PCI_INVALID, AETHER_VIRTIO_PCI_FOUND
};
struct aether_virtio_pci {
    uintptr_t common, device;
    uint64_t notify_physical;
    uint32_t notify_length, notify_multiplier;
    uintptr_t queue_notify[8];
    uintptr_t msix_table;
    uint8_t msix_cap;
    struct aether_pci_device msix_device;
    bool high_mmio;
};
/* Discover and validate modern PCI capabilities before the device is active. */
enum aether_virtio_pci_result aether_virtio_pci_discover(
    const struct aether_pci_device *dev, struct aether_virtio_pci *transport);
/* Negotiate VERSION_1 and the requested low feature bits. */
bool aether_virtio_pci_begin(struct aether_virtio_pci *t, uint32_t wanted,
                             uint32_t *accepted);
uint16_t aether_virtio_pci_queue_size(struct aether_virtio_pci *t, uint16_t queue);
bool aether_virtio_pci_queue_enable(struct aether_virtio_pci *t, uint16_t queue,
    uint16_t size, uint64_t descriptors, uint64_t driver, uint64_t device);
bool aether_virtio_pci_ready(struct aether_virtio_pci *t);
void aether_virtio_pci_notify(struct aether_virtio_pci *t, uint16_t queue);
bool aether_virtio_pci_reset(struct aether_virtio_pci *t);
/* Prepare one masked MSI-X entry targeting an xAPIC. Call during setup. */
bool aether_virtio_pci_msix_prepare(struct aether_virtio_pci *t,
    const struct aether_pci_device *device, uint8_t destination, uint8_t vector);
bool aether_virtio_pci_queue_vector(struct aether_virtio_pci *t,
                                    uint16_t queue, uint16_t entry);
bool aether_virtio_pci_msix_enable(struct aether_virtio_pci *t);
void aether_virtio_pci_msix_mask(struct aether_virtio_pci *t);
void aether_virtio_pci_msix_disable(struct aether_virtio_pci *t);
/* Read device configuration with generation checking. */
bool aether_virtio_pci_config64(struct aether_virtio_pci *t, uint64_t *value);
bool aether_virtio_pci_config_bytes(struct aether_virtio_pci *t, uint8_t *out, unsigned length);
#endif
