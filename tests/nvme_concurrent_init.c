#include "include/aether.h"
static int64_t launch(void) {
    return aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS, (uintptr_t)"reader", 6,
                        AETHER_TASK_RIGHT_AFS_READ);
}
int aether_main(void) {
    int64_t first = launch();
    if (first <= 0) goto fail;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS), blocked = 0;
    bool observed = false;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 300u) {
        int64_t state = aether_call1(AETHER_SYS_TASK_STATUS, first);
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (state == AETHER_TASK_STATUS_BLOCKED) {
            if (!blocked) blocked = now;
            if (now - blocked >= 3) { observed = true; break; }
        } else {
            blocked = 0;
            if (state < 0 || state == AETHER_TASK_STATUS_EXITED) goto fail;
        }
        aether_call0(AETHER_SYS_YIELD);
    }
    if (!observed) goto fail;
    /* Loading the second executable must wait for the first reader's slot. */
    int64_t second = launch();
    if (second <= 0 || aether_call1(AETHER_SYS_TASK_WAIT, first) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, second) != 0) goto fail;
    aether_write("AETHER NVME CONCURRENT PASS\n", sizeof("AETHER NVME CONCURRENT PASS\n") - 1);
    return 0;
fail:
    aether_write("AETHER NVME CONCURRENT FAILED\n", sizeof("AETHER NVME CONCURRENT FAILED\n") - 1);
    return 1;
}
