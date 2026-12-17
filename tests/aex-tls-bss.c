#include "include/aether.h"

static __thread volatile uint8_t zero[96] __attribute__((aligned(64)));

uint64_t aether_main(void) {
    if (((uintptr_t)zero & 63u) != 0) return 1;
    for (unsigned i = 0; i < sizeof(zero); ++i) {
        if (zero[i]) return 1;
        zero[i] = (uint8_t)i;
    }
    aether_write("AETHER TLS BSS OK\n", sizeof("AETHER TLS BSS OK\n") - 1);
    return UINT64_C(0x4145582d52554e31);
}
