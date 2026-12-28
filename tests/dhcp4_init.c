#include "include/aether.h"

int aether_main(void) {
    static const struct aether_task_file_cap iid_key = {
        .name = "ipv6-iid.key", .name_length = 12, .rights = AETHER_TASK_RIGHT_AFS_READ
    };
    int64_t service = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"neighbor", 8, AETHER_SYS_TASK_RIGHT_NET,
        (uintptr_t)&iid_key, 1, 0);
    return service > 0 ? 0 : 1;
}
