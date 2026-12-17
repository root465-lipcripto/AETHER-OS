#include "ioapic.h"
#include "lapic.h"
#include "vm.h"

/* Indirect IOREGSEL/IOWIN accesses are serialized by the single-CPU,
   interrupts-disabled kernel. */
struct ioapic_mmio { volatile uint32_t *base[AETHER_ACPI_IOAPIC_MAX]; unsigned count; };
static struct ioapic_mmio mmio;
static struct aether_ioapic_state snapshots;
static bool active;
static bool read_register(void *context, unsigned c, unsigned reg, uint32_t *value) {
    struct ioapic_mmio *m = context;
    if (c >= m->count || reg > 0xffu || !value) return false;
    m->base[c][0] = reg;
    *value = m->base[c][4];
    return true;
}
static bool write_register(void *context, unsigned c, unsigned reg, uint32_t value) {
    struct ioapic_mmio *m = context;
    if (c >= m->count || reg > 0xffu) return false;
    m->base[c][0] = reg;
    m->base[c][4] = value;
    return true;
}
enum aether_ioapic_result aether_ioapic_init(bool keyboard, bool mouse) {
    if (active) return AETHER_IOAPIC_READY;
    const struct aether_acpi_topology *t = aether_acpi_topology();
    uint8_t destination = aether_lapic_id();
    if (!t || !aether_lapic_timer_active() || destination == 0xff ||
        !t->ioapic_count || t->ioapic_count > AETHER_ACPI_IOAPIC_MAX)
        return AETHER_IOAPIC_UNAVAILABLE;
    bool cpu_found = false;
    for (unsigned i = 0; i < t->cpu_count; ++i)
        if (t->cpus[i].apic_id == destination && (t->cpus[i].flags & 1u)) cpu_found = true;
    if (!cpu_found) return AETHER_IOAPIC_UNAVAILABLE;
    for (unsigned i = 0; i < t->ioapic_count; ++i) {
        uint64_t address = t->ioapics[i].address;
        /* The current direct map supports the usual high MMIO aperture. */
        if (address < UINT64_C(0xf0000000) || (address & 0xfffu) ||
            address == t->lapic_address) return AETHER_IOAPIC_UNAVAILABLE;
        for (unsigned j = 0; j < i; ++j)
            if (address == t->ioapics[j].address) return AETHER_IOAPIC_UNAVAILABLE;
    }
    mmio.count = t->ioapic_count;
    for (unsigned i = 0; i < mmio.count; ++i) {
        uint64_t address = t->ioapics[i].address;
        if (!aether_vm_mark_mmio(address)) return AETHER_IOAPIC_UNAVAILABLE;
        mmio.base[i] = (volatile uint32_t *)(uintptr_t)address;
    }
    /* Materialize callback addresses at runtime for a relocated UEFI kernel.
       A constant aggregate would contain link-time absolute addresses. */
    struct aether_ioapic_access access;
    access.context = &mmio;
    access.read = read_register;
    access.write = write_register;
    __asm__ volatile("" : "+m"(access));
    enum aether_ioapic_result result = aether_ioapic_configure(t, destination,
        keyboard, mouse, &access, &snapshots);
    active = result == AETHER_IOAPIC_READY;
    return result;
}
bool aether_ioapic_active(void) { return active; }
