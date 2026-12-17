#include "kernel_lock.h"
#include "tlb.h"
#include <stdint.h>

static uint32_t kernel_locked;

void aether_kernel_lock(void) {
    while (__atomic_exchange_n(&kernel_locked, 1u, __ATOMIC_ACQUIRE)) {
        /* Interrupt gates clear IF. Service shootdowns while waiting for
           the lock, since the lock owner may be waiting for our acknowledgement. */
        while (__atomic_load_n(&kernel_locked, __ATOMIC_RELAXED)) {
            aether_tlb_poll();
            __asm__ volatile("pause");
        }
    }
    /* Shared supervisor mappings can change while another CPU runs user
       code. Discard stale translations before touching kernel-owned pages.
       User address spaces are exclusive to their running task. */
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=&r"(cr3) : : "memory");
}
void aether_kernel_unlock(void) {
    __atomic_store_n(&kernel_locked, 0u, __ATOMIC_RELEASE);
}
