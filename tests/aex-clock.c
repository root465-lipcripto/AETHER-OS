#include "aether.h"
#include "clock_fixture.h"

uint64_t aether_main(void) {
    uint64_t start=(uint64_t)aether_call0(AETHER_SYS_CLOCK_UTC);
    if (start<FIXTURE_EARLIEST || start>FIXTURE_LATEST) return 1;
    uint64_t ticks=(uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS)-ticks<120u)
        (void)aether_call0(AETHER_SYS_YIELD);
    uint64_t later=(uint64_t)aether_call0(AETHER_SYS_CLOCK_UTC);
    if (later<=start || later>FIXTURE_LATEST) return 2;
    aether_write("AETHER USER UTC CLOCK OK\n", sizeof("AETHER USER UTC CLOCK OK\n")-1u);
    return UINT64_C(0x4145582d52554e31);
}
