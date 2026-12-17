#include "fpu.h"

static const struct aether_fpu_state initial_state = {
    .bytes = {[0] = 0x7f, [1] = 0x03, [24] = 0x80, [25] = 0x1f}
};

_Static_assert(sizeof(struct aether_fpu_state) == 512, "FXSAVE64 area size");
_Static_assert(_Alignof(struct aether_fpu_state) >= 16, "FXSAVE64 alignment");

bool aether_fpu_init_cpu(void) {
    uint32_t a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    const uint32_t required = (1u << 0) | (1u << 24) | (1u << 25) | (1u << 26);
    if ((d & required) != required) return false;
    /* AMD FFXSR skips XMM state at CPL0. Disable it before using FXSAVE. */
    a = 0x80000000u;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (a >= 0x80000001u) {
        a = 0x80000001u;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
        if (d & (1u << 25)) {
            uint32_t low, high;
            __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xc0000080u));
            low &= ~(1u << 14);
            __asm__ volatile("wrmsr" : : "a"(low), "d"(high), "c"(0xc0000080u) : "memory");
            __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(0xc0000080u));
            if (low & (1u << 14)) return false;
        }
    }
    uint64_t cr0, cr4;
    __asm__ volatile("mov %%cr0, %0; mov %%cr4, %1" : "=r"(cr0), "=r"(cr4));
    cr0 = (cr0 & ~((UINT64_C(1) << 2) | (UINT64_C(1) << 3))) |
          (UINT64_C(1) << 1) | (UINT64_C(1) << 5);
    /* Extended XSAVE state is not managed yet. Keep AVX unavailable. */
    cr4 = (cr4 | (UINT64_C(1) << 9) | (UINT64_C(1) << 10)) & ~(UINT64_C(1) << 18);
    __asm__ volatile("mov %0, %%cr0; mov %1, %%cr4" : : "r"(cr0), "r"(cr4) : "memory");
    aether_fpu_restore(&initial_state);
    return true;
}

void aether_fpu_state_init(struct aether_fpu_state *state) {
    for (unsigned i = 0; i < sizeof(state->bytes); ++i)
        state->bytes[i] = initial_state.bytes[i];
}

void aether_fpu_save(struct aether_fpu_state *state) {
    __asm__ volatile("fxsave64 %0" : "=m"(*state) : : "memory");
}

void aether_fpu_restore(const struct aether_fpu_state *state) {
    /* Some AMD CPUs retain x87 pointer fields on restore without a pending
       exception. FNINIT clears them without recording kernel addresses. */
    __asm__ volatile("fninit; fxrstor64 %0" : : "m"(*state) : "memory");
}

void aether_fpu_restore_default(void) {
    aether_fpu_restore(&initial_state);
}
