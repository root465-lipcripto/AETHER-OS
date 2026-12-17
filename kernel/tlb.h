#ifndef AETHER_TLB_H
#define AETHER_TLB_H
#include <stdbool.h>
#include <stdint.h>

#define AETHER_TLB_VECTOR 50u
/* Change enabled state with the kernel lock held and interrupts disabled. */
void aether_tlb_enable(bool enabled);
/* Shared page-table changes require the kernel lock and disabled interrupts. */
void aether_tlb_flush(void);
/* Safe with interrupts disabled while waiting for the kernel lock. */
void aether_tlb_poll(void);
void aether_tlb_interrupt(void);
void aether_tlb_set_root(uint64_t root);
bool aether_tlb_root_in_use(uint64_t root);
#if AETHER_TEST_TLB == 1
bool aether_tlb_test_probe(uintptr_t address, uint64_t expected);
uint64_t aether_tlb_test_flush_count(uint32_t cpu);
/* Switch all CPUs to a test root, or restore each CPU's previous root with 0. */
bool aether_tlb_test_switch_root(uint64_t root);
void aether_tlb_test_restore_local_root(void);
#endif
#endif
