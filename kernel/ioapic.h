#ifndef AETHER_IOAPIC_H
#define AETHER_IOAPIC_H
#include "acpi.h"
#define AETHER_IOAPIC_PINS_MAX 120u
#define AETHER_IOAPIC_MASK (1u << 16)
enum aether_ioapic_result {
    AETHER_IOAPIC_UNAVAILABLE, AETHER_IOAPIC_READY, AETHER_IOAPIC_RESTORE_FAILED
};
/* Indirect register access. A false return means the operation failed. */
struct aether_ioapic_access {
    void *context;
    bool (*read)(void *, unsigned controller, unsigned reg, uint32_t *value);
    bool (*write)(void *, unsigned controller, unsigned reg, uint32_t value);
};
struct aether_ioapic_snapshot {
    unsigned count;
    uint32_t gsi_base;
    uint64_t entries[AETHER_IOAPIC_PINS_MAX];
    bool modified[AETHER_IOAPIC_PINS_MAX];
};
struct aether_ioapic_state {
    unsigned count;
    struct aether_ioapic_snapshot controllers[AETHER_ACPI_IOAPIC_MAX];
};
enum aether_ioapic_result aether_ioapic_configure(
    const struct aether_acpi_topology *topology, uint8_t destination,
    bool keyboard, bool mouse, const struct aether_ioapic_access *access,
    struct aether_ioapic_state *state);
/* Called with interrupts disabled after the local APIC is ready. */
enum aether_ioapic_result aether_ioapic_init(bool keyboard, bool mouse);
bool aether_ioapic_active(void);
#endif
