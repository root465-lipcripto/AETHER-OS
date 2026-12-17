#ifndef AETHER_SMP_H
#define AETHER_SMP_H
#include <stdbool.h>
#include <stdint.h>
#include "acpi.h"
#include "boot_info.h"

/* Secondary CPUs enter long mode, install a halt-only IDT and park.
   No scheduler, allocator or device state is shared with them yet. */
struct aether_smp_result {
    uint32_t online, attempted, failed, unsupported, work_verified, work_failed;
    bool trampoline_ready;
};
struct aether_smp_result aether_smp_start(const struct aether_boot_info *boot,
                                          const struct aether_acpi_topology *topology);
bool aether_smp_cpu_observed(uint32_t index, uint32_t *apic_id,
                              uint64_t *stack_pointer, uint64_t *cr3, uint64_t *timer_ticks, uint64_t *ist_pointer);
#endif
