#include "include/aether.h"

static __attribute__((noinline)) unsigned stack_use(unsigned seed) {
    volatile uint8_t scratch[512];
    for (unsigned i = 0; i < sizeof(scratch); ++i) scratch[i] = (uint8_t)(i + seed);
    return scratch[seed % sizeof(scratch)];
}
int aether_main(int argc, char **argv, uint64_t parent) {
    if (!parent || argc != 9 || !argv || argv[9]) return 1;
    (void)stack_use(17);
    for (unsigned i = 0; i < 8; ++i) {
        if (!argv[i + 1u]) return 2;
        for (unsigned j = 0; j < 63; ++j) if (argv[i + 1u][j] != (char)('a' + i)) return 3;
        if (argv[i + 1u][63]) return 4;
    }
    return 0;
}
