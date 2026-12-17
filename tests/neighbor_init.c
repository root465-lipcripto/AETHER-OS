#include "include/aether.h"

int aether_main(void) {
    int64_t service = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
                                  (uintptr_t)"neighbor", 8, AETHER_SYS_TASK_RIGHT_NET);
    int64_t client = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
                                 (uintptr_t)"neighbor-test", 13, 0);
    if (service <= 0 || client <= 0 ||
        aether_call2(AETHER_SYS_IPC_GRANT, service, client) ||
        aether_call2(AETHER_SYS_IPC_GRANT, client, service) ||
        aether_call3(AETHER_SYS_IPC_SEND, client, (uintptr_t)&service, 8) != 8)
        return 1;
    int64_t result = aether_call1(AETHER_SYS_TASK_WAIT, client);
    (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service);
    (void)aether_call1(AETHER_SYS_TASK_WAIT, service);
    return result;
}
