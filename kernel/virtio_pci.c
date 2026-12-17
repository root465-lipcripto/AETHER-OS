#include "virtio_pci.h"
#include "vm.h"

#define CAP_VENDOR 9u
#define VERSION_1 1u
#define ACK 1u
#define DRIVER 2u
#define DRIVER_OK 4u
#define FEATURES_OK 8u
#define FAILED 128u

static bool config32(const struct aether_pci_device *dev, unsigned offset, uint32_t *v) {
    return offset <= 252 && aether_pci_read_config32(dev, (uint8_t)offset, v);
}
static bool config8(const struct aether_pci_device *dev, unsigned offset, uint8_t *v) {
    uint32_t word;
    if (offset > 255 || !config32(dev, offset & ~3u, &word)) return false;
    *v = (uint8_t)(word >> ((offset & 3u) * 8u));
    return true;
}
static uint8_t read8(uintptr_t p, unsigned offset) {
    return *(volatile uint8_t *)(p + offset);
}
static uint16_t read16(uintptr_t p, unsigned offset) {
    return *(volatile uint16_t *)(p + offset);
}
static uint32_t read32(uintptr_t p, unsigned offset) {
    return *(volatile uint32_t *)(p + offset);
}
static void write8(uintptr_t p, unsigned offset, uint8_t v) {
    *(volatile uint8_t *)(p + offset) = v;
}
static void write16(uintptr_t p, unsigned offset, uint16_t v) {
    *(volatile uint16_t *)(p + offset) = v;
}
static void write32(uintptr_t p, unsigned offset, uint32_t v) {
    *(volatile uint32_t *)(p + offset) = v;
}
static void write64(uintptr_t p, unsigned offset, uint64_t v) {
    write32(p, offset, (uint32_t)v);
    write32(p, offset + 4u, (uint32_t)(v >> 32));
}

/* MSI-X table entries are 16 bytes. Keep the function masked while the
   device's queue-to-entry mapping is being established. */
bool aether_virtio_pci_msix_prepare(struct aether_virtio_pci *t,
    const struct aether_pci_device *dev, uint8_t destination, uint8_t vector) {
    if (!t || !dev || destination == 0xff || vector < 0x40 || vector >= 0xf0)
        return false;
    uint32_t status;
    uint8_t cap;
    if (!config32(dev, 4, &status) || !(status & (1u << 20)) ||
        !config8(dev, 0x34, &cap)) return false;
    bool seen[64] = {0};
    while (cap) {
        uint8_t id, next;
        if (cap < 0x40 || (cap & 3u) || seen[cap / 4u] ||
            !config8(dev, cap, &id) || !config8(dev, cap + 1u, &next)) return false;
        seen[cap / 4u] = true;
        if (id == 0x11u) {
            uint32_t header, table;
            if (cap > 0xf4u || !config32(dev, cap, &header) ||
                !config32(dev, cap + 4u, &table)) return false;
            uint16_t control = (uint16_t)(header >> 16);
            unsigned bir = table & 7u;
            uint64_t base, size, offset = table & ~UINT32_C(7);
            uint64_t bytes = ((uint64_t)(control & 0x7ffu) + 1u) * 16u;
            if (bir >= 6 || !aether_pci_memory_bar(dev, bir, &base, &size) ||
                offset > size || bytes > size - offset || base > UINT64_MAX - offset)
                return false;
            uintptr_t entry;
            if (!aether_vm_map_mmio(base + offset, 16, &entry) ||
                !aether_pci_write_config16(dev, cap + 2u, control | 0xc000u))
                return false;
            t->msix_cap = cap;
            t->msix_device = *dev;
            t->msix_table = entry;
            write32(entry, 12, 1);
            write32(entry, 0, 0xfee00000u | (uint32_t)destination << 12);
            write32(entry, 4, 0);
            write32(entry, 8, vector);
            __asm__ volatile("mfence" ::: "memory");
            write32(entry, 12, 0);
            (void)read32(entry, 12);
            return true;
        }
        cap = next;
    }
    return false;
}

bool aether_virtio_pci_queue_vector(struct aether_virtio_pci *t,
                                    uint16_t queue, uint16_t entry) {
    if (!t || !t->common || !t->msix_cap || queue >= 8) return false;
    write16(t->common, 22, queue);
    write16(t->common, 26, entry);
    return read16(t->common, 26) == entry;
}
bool aether_virtio_pci_msix_enable(struct aether_virtio_pci *t) {
    uint32_t header;
    if (!t || !t->msix_cap || !config32(&t->msix_device, t->msix_cap, &header) ||
        !aether_pci_write_config16(&t->msix_device, t->msix_cap + 2u,
                                  ((uint16_t)(header >> 16) | 0x8000u) & ~0x4000u) ||
        !config32(&t->msix_device, t->msix_cap, &header)) return false;
    return ((header >> 16) & 0xc000u) == 0x8000u;
}
void aether_virtio_pci_msix_mask(struct aether_virtio_pci *t) {
    uint32_t header;
    if (t && t->msix_cap && config32(&t->msix_device, t->msix_cap, &header))
        (void)aether_pci_write_config16(&t->msix_device, t->msix_cap + 2u,
                                       (uint16_t)(header >> 16) | 0x4000u);
}
void aether_virtio_pci_msix_disable(struct aether_virtio_pci *t) {
    uint32_t header;
    if (!t || !t->msix_cap) return;
    if (config32(&t->msix_device, t->msix_cap, &header))
        (void)aether_pci_write_config16(&t->msix_device, t->msix_cap + 2u,
                                       (uint16_t)(header >> 16) & ~0x8000u);
    t->msix_cap = 0;
    t->msix_table = 0;
}
enum aether_virtio_pci_result aether_virtio_pci_discover(
    const struct aether_pci_device *dev, struct aether_virtio_pci *t) {
    if (!dev || !t) return AETHER_VIRTIO_PCI_INVALID;
    *t = (struct aether_virtio_pci){0};
    uint32_t status;
    uint8_t cap;
    if (!config32(dev, 4, &status) || !(status & (1u << 20)))
        return AETHER_VIRTIO_PCI_ABSENT;
    if (!config8(dev, 0x34, &cap)) return AETHER_VIRTIO_PCI_INVALID;
    bool seen[64] = {0}, found = false;
    uint64_t bases[6] = {0}, sizes[6] = {0};
    uint64_t common = 0, notify = 0, device = 0, isr = 0;
    uint32_t notify_len = 0, multiplier = 0;
    while (cap) {
        if (cap < 0x40 || (cap & 3u) || seen[cap / 4u]) return AETHER_VIRTIO_PCI_INVALID;
        seen[cap / 4u] = true;
        uint8_t id, next, len, kind, bar;
        if (!config8(dev, cap, &id) || !config8(dev, cap + 1u, &next))
            return AETHER_VIRTIO_PCI_INVALID;
        if (id == CAP_VENDOR) {
            if (!config8(dev, cap + 2u, &len) || !config8(dev, cap + 3u, &kind))
                return AETHER_VIRTIO_PCI_INVALID;
            if (kind >= 1 && kind <= 4) {
                found = true;
                if (len < (kind == 2 ? 20u : 16u) || (unsigned)cap + len > 256u ||
                    !config8(dev, cap + 4u, &bar)) return AETHER_VIRTIO_PCI_INVALID;
                if (bar >= 6) { cap = next; continue; }
                uint32_t offset, length, factor = 0;
                if (!config32(dev, cap + 8u, &offset) || !config32(dev, cap + 12u, &length) ||
                    (kind == 2 && !config32(dev, cap + 16u, &factor)))
                    return AETHER_VIRTIO_PCI_INVALID;
                if (!sizes[bar] && !aether_pci_memory_bar(dev, bar, &bases[bar], &sizes[bar]))
                    return AETHER_VIRTIO_PCI_INVALID;
                if (offset > sizes[bar] || !length || length > sizes[bar] - offset ||
                    bases[bar] > UINT64_MAX - offset) return AETHER_VIRTIO_PCI_INVALID;
                uint64_t address = bases[bar] + offset;
                if (length > UINT64_MAX - address) return AETHER_VIRTIO_PCI_INVALID;
                if (kind == 1 && !common && length >= 56 && !(address & 3u)) common = address;
                if (kind == 2 && !notify && length >= 2 && !(address & 1u)) {
                    notify = address; notify_len = length; multiplier = factor;
                }
                if (kind == 3 && !isr && length >= 1) isr = address;
                if (kind == 4 && !device && length >= 8 && !(address & 3u)) device = address;
            }
        }
        cap = next;
    }
    if (!found) return AETHER_VIRTIO_PCI_ABSENT;
    uintptr_t common_base, device_base;
    if (!common || !notify || !device || !isr ||
        !aether_vm_map_mmio(common, 56, &common_base) ||
        !aether_vm_map_mmio(device, 8, &device_base)) return AETHER_VIRTIO_PCI_INVALID;
    uint32_t command;
    if (!aether_pci_read_config32(dev, 4, &command) ||
        !aether_pci_write_config16(dev, 4, (uint16_t)command | 6u))
        return AETHER_VIRTIO_PCI_INVALID;
    t->common = common_base; t->notify_physical = notify;
    t->device = device_base; t->notify_length = notify_len;
    t->notify_multiplier = multiplier;
    t->high_mmio = common >= AETHER_VM_DIRECT_MAP_LIMIT || device >= AETHER_VM_DIRECT_MAP_LIMIT;
    return AETHER_VIRTIO_PCI_FOUND;
}
bool aether_virtio_pci_reset(struct aether_virtio_pci *t) {
    if (t && t->common) {
        write8(t->common, 20, 0);
        for (unsigned i = 0; i < 1000000u && read8(t->common, 20); ++i) { }
        if (read8(t->common, 20)) return false;
        for (unsigned i = 0; i < 8; ++i) t->queue_notify[i] = 0;
        return true;
    }
    return false;
}
bool aether_virtio_pci_begin(struct aether_virtio_pci *t, uint32_t wanted, uint32_t *accepted) {
    if (!t || !t->common || !accepted) return false;
    if (!aether_virtio_pci_reset(t)) return false;
    write8(t->common, 20, ACK);
    write8(t->common, 20, ACK | DRIVER);
    write32(t->common, 0, 1);
    if (!(read32(t->common, 4) & VERSION_1)) goto failed;
    write32(t->common, 0, 0);
    *accepted = read32(t->common, 4) & wanted;
    write32(t->common, 8, 0); write32(t->common, 12, *accepted);
    write32(t->common, 8, 1); write32(t->common, 12, VERSION_1);
    write8(t->common, 20, ACK | DRIVER | FEATURES_OK);
    if (!(read8(t->common, 20) & FEATURES_OK)) goto failed;
    return true;
failed:
    write8(t->common, 20, ACK | DRIVER | FAILED);
    return false;
}
uint16_t aether_virtio_pci_queue_size(struct aether_virtio_pci *t, uint16_t queue) {
    if (!t || !t->common || queue >= 8) return 0;
    write16(t->common, 22, queue);
    if (read16(t->common, 28)) return 0;
    return read16(t->common, 24);
}
bool aether_virtio_pci_queue_enable(struct aether_virtio_pci *t, uint16_t queue,
    uint16_t size, uint64_t descriptors, uint64_t driver, uint64_t device) {
    uint16_t maximum = aether_virtio_pci_queue_size(t, queue);
    if (!maximum || !size || size > maximum || (size & (size - 1u)) ||
        (descriptors & 15u) || (driver & 1u) || (device & 3u)) return false;
    uint64_t offset = (uint64_t)read16(t->common, 30) * t->notify_multiplier;
    uintptr_t notify;
    if (offset > t->notify_length || t->notify_length - offset < 2 ||
        offset > UINT64_MAX - t->notify_physical ||
        ((t->notify_physical + offset) & 1u) ||
        !aether_vm_map_mmio(t->notify_physical + offset, 2, &notify)) return false;
    write16(t->common, 24, size);
    write64(t->common, 32, descriptors);
    write64(t->common, 40, driver);
    write64(t->common, 48, device);
    __asm__ volatile("mfence" ::: "memory");
    write16(t->common, 28, 1);
    t->queue_notify[queue] = notify;
    if (t->notify_physical + offset >= AETHER_VM_DIRECT_MAP_LIMIT) t->high_mmio = true;
    return read16(t->common, 28) == 1;
}
bool aether_virtio_pci_ready(struct aether_virtio_pci *t) {
    if (!t || !t->common || !t->queue_notify[0]) return false;
    write8(t->common, 20, ACK | DRIVER | FEATURES_OK | DRIVER_OK);
    return (read8(t->common, 20) & (DRIVER_OK | FAILED | 64u)) == DRIVER_OK;
}
void aether_virtio_pci_notify(struct aether_virtio_pci *t, uint16_t queue) {
    if (t && queue < 8 && t->queue_notify[queue]) write16(t->queue_notify[queue], 0, queue);
}
bool aether_virtio_pci_config_bytes(struct aether_virtio_pci *t, uint8_t *out, unsigned length) {
    if (!t || !t->common || !t->device || !out || length > 8) return false;
    for (unsigned i = 0; i < 100; ++i) {
        uint8_t generation = read8(t->common, 21);
        for (unsigned j = 0; j < length; ++j) out[j] = read8(t->device, j);
        if (generation == read8(t->common, 21)) return true;
    }
    return false;
}
bool aether_virtio_pci_config64(struct aether_virtio_pci *t, uint64_t *value) {
    if (!t || !t->common || !t->device || !value) return false;
    for (unsigned i = 0; i < 100; ++i) {
        uint8_t generation = read8(t->common, 21);
        uint32_t low = read32(t->device, 0), high = read32(t->device, 4);
        if (generation == read8(t->common, 21)) {
            *value = ((uint64_t)high << 32) | low;
            return true;
        }
    }
    return false;
}
