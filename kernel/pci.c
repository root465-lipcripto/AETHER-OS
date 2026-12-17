#include "pci.h"

#define PCI_ADDRESS_PORT 0x0cf8u
#define PCI_DATA_PORT 0x0cfcu
#define PCI_CONFIG_ENABLE UINT32_C(0x80000000)
#define PCI_BUS_MAX 256u
#define PCI_DEVICE_MAX 32u
#define PCI_FUNCTION_MAX 8u

static struct aether_pci_device devices[AETHER_PCI_DEVICE_MAX];
static uint32_t device_count;
static bool scanned;
static bool truncated;

static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t config_read(uint8_t bus, uint8_t device, uint8_t function,
                            uint8_t offset) {
    uint32_t address = PCI_CONFIG_ENABLE | ((uint32_t)bus << 16) |
        ((uint32_t)device << 11) | ((uint32_t)function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_ADDRESS_PORT, address);
    return inl(PCI_DATA_PORT);
}

bool aether_pci_read_config32(const struct aether_pci_device *device,
                              uint8_t offset, uint32_t *value_out) {
    if (!device || !value_out || (offset & 3u) != 0) return false;
    *value_out = config_read(device->bus, device->device, device->function, offset);
    return true;
}

bool aether_pci_write_config16(const struct aether_pci_device *device,
                               uint8_t offset, uint16_t value) {
    if (!device || (offset & 1u) != 0) return false;
    uint32_t address = PCI_CONFIG_ENABLE | ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) | ((uint32_t)device->function << 8) |
        ((uint32_t)offset & 0xfcu);
    outl(PCI_ADDRESS_PORT, address);
    __asm__ volatile("outw %0, %1" : : "a"(value),
                     "Nd"((uint16_t)(PCI_DATA_PORT + (offset & 2u))));
    return true;
}

bool aether_pci_write_config32(const struct aether_pci_device *device,
                               uint8_t offset, uint32_t value) {
    if (!device || (offset & 3u)) return false;
    uint32_t address = PCI_CONFIG_ENABLE | ((uint32_t)device->bus << 16) |
        ((uint32_t)device->device << 11) | ((uint32_t)device->function << 8) | offset;
    outl(PCI_ADDRESS_PORT, address);
    outl(PCI_DATA_PORT, value);
    return true;
}

bool aether_pci_memory_bar(const struct aether_pci_device *device, unsigned index,
                            uint64_t *base, uint64_t *size) {
    if (!device || !base || !size || device->header_type != 0 || index >= 6) return false;
    for (unsigned i = 0; i < index; ++i) {
        uint32_t bar;
        if (!aether_pci_read_config32(device, (uint8_t)(0x10u + 4u * i), &bar)) return false;
        if (!(bar & 1u) && ((bar >> 1) & 3u) == 2u) {
            if (++i == index) return false;
        }
    }
    uint8_t offset = (uint8_t)(0x10u + 4u * index);
    uint32_t low, high = 0, command, mask_low, mask_high = 0;
    if (!aether_pci_read_config32(device, offset, &low) || (low & 1u) ||
        !aether_pci_read_config32(device, 4, &command)) return false;
    unsigned type = (low >> 1) & 3u;
    bool wide = type == 2;
    if ((type != 0 && !wide) || (wide && index == 5)) return false;
    if (wide && !aether_pci_read_config32(device, offset + 4u, &high)) return false;
    if (!aether_pci_write_config16(device, 4, (uint16_t)command & ~3u)) return false;
    bool ok = aether_pci_write_config32(device, offset, UINT32_MAX);
    if (wide) ok = aether_pci_write_config32(device, offset + 4u, UINT32_MAX) && ok;
    ok = aether_pci_read_config32(device, offset, &mask_low) && ok;
    if (wide) ok = aether_pci_read_config32(device, offset + 4u, &mask_high) && ok;
    (void)aether_pci_write_config32(device, offset, low);
    if (wide) (void)aether_pci_write_config32(device, offset + 4u, high);
    (void)aether_pci_write_config16(device, 4, (uint16_t)command);
    if (!ok) return false;
    uint64_t address = ((uint64_t)high << 32) | (low & ~UINT32_C(15));
    uint64_t mask = ((uint64_t)mask_high << 32) | (mask_low & ~UINT32_C(15));
    if (!wide) mask |= UINT64_C(0xffffffff00000000);
    uint64_t length = ~mask + 1u;
    if (!address || !length || (length & (length - 1u)) || (address & (length - 1u)))
        return false;
    *base = address;
    *size = length;
    return true;
}

static void record_function(uint8_t bus, uint8_t device, uint8_t function) {
    uint32_t identity = config_read(bus, device, function, 0);
    uint16_t vendor = (uint16_t)identity;
    if (vendor == 0xffffu) return;
    if (device_count == AETHER_PCI_DEVICE_MAX) {
        truncated = true;
        return;
    }
    uint32_t class_revision = config_read(bus, device, function, 8);
    uint32_t header = config_read(bus, device, function, 0x0cu);
    devices[device_count++] = (struct aether_pci_device) {
        .bus = bus,
        .device = device,
        .function = function,
        .header_type = (uint8_t)(header >> 16) & 0x7fu,
        .vendor_id = vendor,
        .device_id = (uint16_t)(identity >> 16),
        .class_code = (uint8_t)(class_revision >> 24),
        .subclass = (uint8_t)(class_revision >> 16),
        .programming_interface = (uint8_t)(class_revision >> 8),
        .revision = (uint8_t)class_revision,
    };
}

uint32_t aether_pci_scan(void) {
    if (scanned) return device_count;
    device_count = 0;
    truncated = false;
    for (uint32_t bus = 0; bus < PCI_BUS_MAX; ++bus) {
        for (uint32_t dev = 0; dev < PCI_DEVICE_MAX; ++dev) {
            uint32_t identity = config_read((uint8_t)bus, (uint8_t)dev, 0, 0);
            if ((uint16_t)identity == 0xffffu) continue;
            record_function((uint8_t)bus, (uint8_t)dev, 0);
            uint8_t header_type = (uint8_t)(config_read((uint8_t)bus,
                (uint8_t)dev, 0, 0x0cu) >> 16);
            if ((header_type & 0x80u) == 0) continue;
            for (uint32_t function = 1; function < PCI_FUNCTION_MAX; ++function)
                record_function((uint8_t)bus, (uint8_t)dev,
                                (uint8_t)function);
        }
    }
    scanned = true;
    return device_count;
}

uint32_t aether_pci_count(void) { return device_count; }

bool aether_pci_get(uint32_t index, struct aether_pci_device *device_out) {
    if (!scanned || !device_out || index >= device_count) return false;
    *device_out = devices[index];
    return true;
}

bool aether_pci_scan_truncated(void) { return truncated; }
