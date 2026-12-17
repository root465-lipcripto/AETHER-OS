#include "include/aether.h"

int aether_main(void) {
    int64_t child = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
        (uintptr_t)"worker", 6, AETHER_TASK_RIGHT_AFS_WRITE);
    uint8_t command = 1, ack = 0;
    uint64_t sender = 0;
    if (child <= 0 || aether_call3(AETHER_SYS_IPC_SEND, child, (uintptr_t)&command, 1) != 1 ||
        aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&ack, 1,
                     (uintptr_t)&sender) != 1 || sender != (uint64_t)child || ack != 1)
        goto failed;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 20u)
        aether_call0(AETHER_SYS_YIELD);
    if (aether_call1(AETHER_SYS_TASK_STATUS, child) != AETHER_TASK_STATUS_BLOCKED ||
        aether_call1(AETHER_SYS_TASK_TERMINATE, child) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, child) != -125) goto failed;
    aether_write("AETHER JOURNAL LAST TASK EXIT\n", sizeof("AETHER JOURNAL LAST TASK EXIT\n") - 1);
    return 0;
failed:
    aether_write("AETHER ASYNC WRITE FAILED\n", sizeof("AETHER ASYNC WRITE FAILED\n") - 1);
    return 1;
}
