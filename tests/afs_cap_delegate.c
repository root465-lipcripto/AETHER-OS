#include "include/aether.h"

int aether_main(void) {
    struct aether_task_file_cap cap = {
        .name = "plain.txt", .name_length = 9, .rights = AETHER_TASK_RIGHT_AFS_RENAME
    };
    int64_t result = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"cap-delegate.aex", 16, 0, (uintptr_t)&cap, 1, 0);
    if (result != -AETHER_EPERM) return 1;
    cap.rights = AETHER_TASK_RIGHT_AFS_DELETE;
    result = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"cap-delegate.aex", 16, 0, (uintptr_t)&cap, 1, 0);
    return result == -AETHER_EPERM ? 0 : 2;
}
