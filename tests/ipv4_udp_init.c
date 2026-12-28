#include "include/aether.h"

int aether_main(void) {
    static const struct aether_task_file_cap iid_key = {
        .name = "ipv6-iid.key", .name_length = 12, .rights = AETHER_TASK_RIGHT_AFS_READ
    };
    int64_t service = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"neighbor", 8, AETHER_SYS_TASK_RIGHT_NET,
        (uintptr_t)&iid_key, 1, 0);
    int64_t client = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
        (uintptr_t)"neighbor-test", 13, 0);
    if (service <= 0 || client <= 0 ||
        aether_call2(AETHER_SYS_IPC_GRANT, service, client) ||
        aether_call2(AETHER_SYS_IPC_GRANT, client, service) ||
        aether_call3(AETHER_SYS_IPC_SEND, client, (uintptr_t)&service, sizeof(service)) != sizeof(service))
        return 1;
    int64_t result = aether_call1(AETHER_SYS_TASK_WAIT, client);
    (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service);
    (void)aether_call1(AETHER_SYS_TASK_WAIT, service);
    return result;
}
