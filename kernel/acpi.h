#ifndef AETHER_ACPI_H
#define AETHER_ACPI_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_ACPI_CPU_MAX 64u
#define AETHER_ACPI_IOAPIC_MAX 8u
#define AETHER_ACPI_OVERRIDE_MAX 24u
struct aether_acpi_cpu {
    uint32_t firmware_id, apic_id, flags;
    bool x2apic;
};
struct aether_acpi_ioapic {
    uint32_t address, gsi_base;
    uint8_t id;
};
struct aether_acpi_override {
    uint32_t gsi;
    uint16_t flags;
    uint8_t bus, source;
};
struct aether_acpi_topology {
    uint64_t lapic_address;
    uint64_t reset_address;
    uint64_t pm1a_control_address, pm1b_control_address;
    uint64_t sleep_control_address;
    uint64_t dsdt_address;
    uint32_t flags, cpu_count, ioapic_count, override_count;
    uint8_t reset_address_space, reset_width, reset_offset, reset_value;
    uint8_t pm1_control_length, s5_type_a, s5_type_b;
    uint8_t sleep_control_space;
    bool reset_supported;
    bool shutdown_supported;
    bool shutdown_hw_reduced;
    struct aether_acpi_cpu cpus[AETHER_ACPI_CPU_MAX];
    struct aether_acpi_ioapic ioapics[AETHER_ACPI_IOAPIC_MAX];
    struct aether_acpi_override overrides[AETHER_ACPI_OVERRIDE_MAX];
};
/* The reader must reject ranges outside accessible firmware memory. */
typedef bool (*aether_acpi_read_fn)(void *context, uint64_t address, void *out, size_t length);
bool aether_acpi_discover(aether_acpi_read_fn read, void *context, uint64_t rsdp,
                          struct aether_acpi_topology *result);
struct aether_boot_info;
bool aether_acpi_init(const struct aether_boot_info *info);
const struct aether_acpi_topology *aether_acpi_topology(void);
/* Requests a firmware-declared ACPI reset, then uses the legacy 8042 fallback. */
_Noreturn void aether_acpi_reboot(void);
_Noreturn void aether_acpi_poweroff(void);
#endif
