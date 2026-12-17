#include "include/aether.h"

static uint8_t replacement[8192];

static int64_t launch(void) {
    return aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS, (uintptr_t)"reader", 6,
                        AETHER_TASK_RIGHT_AFS_READ);
}

static bool wait_blocked(int64_t child) {
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    uint64_t blocked_since = 0;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 300u) {
        int64_t state = aether_call1(AETHER_SYS_TASK_STATUS, child);
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (state == AETHER_TASK_STATUS_BLOCKED) {
            if (!blocked_since) blocked_since = now;
            if (now - blocked_since >= 3u) return true;
        } else {
            blocked_since = 0;
        }
        if (state < 0 || state == AETHER_TASK_STATUS_EXITED) return false;
        aether_call0(AETHER_SYS_YIELD);
    }
    return false;
}

int aether_main(void) {
    int64_t child = launch();
    if (child <= 0 || !wait_blocked(child)) goto failed;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 5u) {
        if (aether_call1(AETHER_SYS_TASK_STATUS, child) != AETHER_TASK_STATUS_BLOCKED)
            goto failed;
    }
    aether_write("AETHER OTHER TASK RAN WHILE STORAGE BLOCKED\n",
                 sizeof("AETHER OTHER TASK RAN WHILE STORAGE BLOCKED\n") - 1);
    if (aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) goto failed;

    child = launch();
    if (child <= 0 || !wait_blocked(child)) goto failed;
    for (unsigned i = 0; i < sizeof(replacement); ++i)
        replacement[i] = (uint8_t)(i * 13u + (i / 4096u) * 29u + 7u);
    if (aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"payload.bin", 11,
                        (uintptr_t)replacement, sizeof(replacement), 0, 0) != sizeof(replacement))
        goto failed;
    /* A writer now waits for an owned read slot. The reader can finish
       before the write starts or report a generation change. */
    int64_t read_result = aether_call1(AETHER_SYS_TASK_WAIT, child);
    if (read_result != 0 && read_result != 11) goto failed;

    child = launch();
    if (child <= 0 || !wait_blocked(child) ||
        aether_call1(AETHER_SYS_TASK_TERMINATE, child) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, child) != -125) goto failed;
    child = launch();
    if (child <= 0 || aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) goto failed;
    int64_t first = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS, (uintptr_t)"gated", 5,
                                 AETHER_TASK_RIGHT_AFS_READ);
    int64_t second = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS, (uintptr_t)"gated", 5,
                                  AETHER_TASK_RIGHT_AFS_READ);
    uint8_t gate = 1;
    if (first <= 0 || second <= 0 ||
        aether_call3(AETHER_SYS_IPC_SEND, first, (uintptr_t)&gate, 1) != 1 ||
        aether_call3(AETHER_SYS_IPC_SEND, second, (uintptr_t)&gate, 1) != 1 ||
        aether_call1(AETHER_SYS_TASK_WAIT, first) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, second) != 0) goto failed;
    aether_write("AETHER CONCURRENT STORAGE READS PASS\n",
                 sizeof("AETHER CONCURRENT STORAGE READS PASS\n") - 1);
    aether_write("AETHER STORAGE WAIT PASS\n", sizeof("AETHER STORAGE WAIT PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER STORAGE WAIT FAILED\n", sizeof("AETHER STORAGE WAIT FAILED\n") - 1);
    return 1;
}
