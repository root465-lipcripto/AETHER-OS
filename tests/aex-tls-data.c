#include "include/aether.h"

static volatile uint64_t ordinary = UINT64_C(0x1020304050607080);
static volatile uint64_t ordinary_zero;
static __thread volatile uint64_t initialized = UINT64_C(0x8877665544332211);

uint64_t aether_main(void) {
    if (ordinary != UINT64_C(0x1020304050607080) || ordinary_zero ||
        initialized != UINT64_C(0x8877665544332211)) return 1;
    initialized = 42;
    ordinary_zero = 17;
    (void)aether_call0(AETHER_SYS_YIELD);
    if (initialized != 42 || ordinary_zero != 17) return 1;
    aether_write("AETHER TLS DATA OK\n", sizeof("AETHER TLS DATA OK\n") - 1);
    return UINT64_C(0x4145582d52554e31);
}
