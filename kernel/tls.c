#include "tls.h"

/* FSGSBASE stays disabled so user code cannot change bases behind the
   scheduler's back. GS remains available for the AP startup machinery. */
void aether_tls_init_cpu(void) {
    uint64_t cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 &= ~(UINT64_C(1) << 16);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
    aether_tls_set_base(0);
}

void aether_tls_set_base(uint64_t base) {
    __asm__ volatile("wrmsr" : : "c"(0xc0000100u), "a"((uint32_t)base),
                     "d"((uint32_t)(base >> 32)) : "memory");
}
