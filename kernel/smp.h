#ifndef AETHER_SMP_H
#define AETHER_SMP_H
#include <stdbool.h>
#include <stdint.h>
#include "acpi.h"
#include "boot_info.h"

#define AETHER_SMP_CPU_MAX AETHER_ACPI_CPU_MAX
/* CPU zero is the bootstrap processor. Other indices are assigned at startup. */
struct aether_smp_result {
    uint32_t online, attempted, failed, unsupported, work_verified, work_failed;
    bool trampoline_ready;
};
struct aether_smp_result aether_smp_start(const struct aether_boot_info *boot,
                                          const struct aether_acpi_topology *topology);
bool aether_smp_cpu_observed(uint32_t index, uint32_t *apic_id,
                              uint64_t *stack_pointer, uint64_t *cr3, uint64_t *timer_ticks, uint64_t *ist_pointer);
uint32_t aether_smp_cpu_index(void);
uint32_t aether_smp_cpu_count(void);
uint8_t aether_smp_apic_id(uint32_t cpu);
void aether_smp_set_rsp0(uint32_t cpu, uintptr_t stack);
/* Enable AP scheduling for a user session, or wait for APs to return to workers. */
bool aether_smp_scheduler_enable(bool enabled);
#endif
