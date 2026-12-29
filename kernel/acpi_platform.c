#include "acpi.h"
#include "boot_info.h"
#include "vm.h"

static struct aether_acpi_topology discovered;
static bool available;
/* Only firmware-declared ACPI ranges are read as tables. BIOS discovery also
   reads the architecturally specified low-memory search areas. */
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }
static bool contains(uint64_t base, uint64_t size, uint64_t address, size_t length) {
    return address >= base && address - base <= size && length <= size - (address - base);
}
static bool firmware_read(void *context, uint64_t address, void *out, size_t length) {
    const struct aether_boot_info *info = context;
    if (!length || !address || address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        length > AETHER_VM_DIRECT_MAP_LIMIT - address) return false;
    bool allowed = info->firmware_type == AETHER_FIRMWARE_BIOS &&
        (contains(0x400, 0x100, address, length) ||
         contains(0x80000, 0x20000, address, length) ||
         contains(0xe0000, 0x20000, address, length));
    const uint8_t *map = (const uint8_t *)(uintptr_t)info->memory_map_address;
    for (uint64_t off = 0; !allowed && off < info->memory_map_size;
         off += info->memory_descriptor_size) {
        const uint8_t *d = map + off;
        uint64_t base, size;
        if (info->firmware_type == AETHER_FIRMWARE_UEFI) {
            uint32_t type = le32(d);
            if (type != 9 && type != 10) continue;
            base = le64(d + 8);
            uint64_t pages = le64(d + 24);
            if (pages > UINT64_MAX / 4096u) continue;
            size = pages * 4096u;
        } else {
            uint32_t type = le32(d + 16);
            if (!(le32(d + 20) & 1u)) continue;
            /* Some BIOS implementations place ACPI tables in reserved E820
               RAM. Follow only firmware-provided table pointers in it. */
            if (type != 2 && type != 3 && type != 4) continue;
            base = le64(d); size = le64(d + 8);
        }
        allowed = contains(base, size, address, length);
    }
    if (!allowed) return false;
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)address;
    uint8_t *dst = out;
    for (size_t i = 0; i < length; ++i) dst[i] = src[i];
    return true;
}
static uint64_t scan_rsdp(const struct aether_boot_info *info, uint64_t base, uint32_t length) {
    uint8_t bytes[20];
    for (uint32_t off = 0; off + sizeof(bytes) <= length; off += 16) {
        if (!firmware_read((void *)info, base + off, bytes, sizeof(bytes))) continue;
        const char signature[] = "RSD PTR ";
        unsigned i = 0;
        for (; i < 8 && bytes[i] == (uint8_t)signature[i]; ++i) {}
        if (i != 8) continue;
        uint8_t sum = 0;
        for (i = 0; i < sizeof(bytes); ++i) sum = (uint8_t)(sum + bytes[i]);
        if (!sum) return base + off;
    }
    return 0;
}
bool aether_acpi_init(const struct aether_boot_info *info) {
    available = false;
    if (!info || info->magic != AETHER_BOOT_INFO_MAGIC ||
        info->version != AETHER_BOOT_INFO_VERSION || info->size < sizeof(*info) ||
        !info->memory_descriptor_size || !info->memory_map_size ||
        info->memory_map_size % info->memory_descriptor_size ||
        info->memory_map_address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        info->memory_map_size > AETHER_VM_DIRECT_MAP_LIMIT - info->memory_map_address)
        return false;
    if (info->firmware_type == AETHER_FIRMWARE_UEFI) {
        if (info->memory_descriptor_size < 40) return false;
    } else if (info->firmware_type == AETHER_FIRMWARE_BIOS) {
        if (info->memory_descriptor_size < 24) return false;
    } else return false;
    uint64_t rsdp = info->acpi_rsdp_address;
    if (!rsdp && info->firmware_type == AETHER_FIRMWARE_BIOS) {
        uint8_t bda[2];
        if (firmware_read((void *)info, 0x40e, bda, 2)) {
            uint32_t ebda = (uint32_t)(bda[0] | (uint16_t)bda[1] << 8) << 4;
            if (ebda >= 0x80000 && ebda <= 0x9fc00) rsdp = scan_rsdp(info, ebda, 1024);
        }
        if (!rsdp) rsdp = scan_rsdp(info, 0xe0000, 0x20000);
    }
    available = aether_acpi_discover(firmware_read, (void *)info, rsdp, &discovered);
    return available;
}
const struct aether_acpi_topology *aether_acpi_topology(void) {
    return available ? &discovered : 0;
}
static inline void acpi_outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint8_t acpi_inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static inline void acpi_outw(uint16_t port, uint16_t value) {
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint16_t acpi_inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
_Noreturn void aether_acpi_reboot(void) {
    if (available && discovered.reset_supported)
        acpi_outb((uint16_t)discovered.reset_address, discovered.reset_value);
    /* Some firmware omits the FADT reset register. Request a 8042 reset. */
    for (uint32_t spin = 0; spin < 1000000u; ++spin) {
        if ((acpi_inb(0x64u) & 2u) == 0) {
            acpi_outb(0x64u, 0xfeu);
            break;
        }
    }
    for (;;) __asm__ volatile("cli; hlt" ::: "memory");
}
_Noreturn void aether_acpi_poweroff(void) {
    if (available && discovered.shutdown_supported) {
        if (discovered.shutdown_hw_reduced) {
            uint8_t value = (uint8_t)((discovered.s5_type_a << 2) | (1u << 5));
            acpi_outb((uint16_t)discovered.sleep_control_address, value);
            for (;;) __asm__ volatile("cli; hlt" ::: "memory");
        }
        const uint16_t sleep_mask = (uint16_t)((7u << 10) | (1u << 13));
        uint16_t value = acpi_inw((uint16_t)discovered.pm1a_control_address);
        value = (uint16_t)((value & ~sleep_mask) |
                           ((uint16_t)discovered.s5_type_a << 10) | (1u << 13));
        acpi_outw((uint16_t)discovered.pm1a_control_address, value);
        if (discovered.pm1b_control_address) {
            value = acpi_inw((uint16_t)discovered.pm1b_control_address);
            value = (uint16_t)((value & ~sleep_mask) |
                               ((uint16_t)discovered.s5_type_b << 10) | (1u << 13));
            acpi_outw((uint16_t)discovered.pm1b_control_address, value);
        }
    }
    for (;;) __asm__ volatile("cli; hlt" ::: "memory");
}
