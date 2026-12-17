#include "include/aether.h"
#include "afs_path_cap_fixture.h"

static char data[16];
static uint64_t thread_probe(void *argument) {
    (void)argument;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)CAP_PATH, CAP_LENGTH,
                        0, (uintptr_t)data, sizeof(data), 0) != 4) return 1;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)CAP_OTHER, sizeof(CAP_OTHER) - 1u,
                        0, (uintptr_t)data, sizeof(data), 0) != -AETHER_EACCES) return 2;
    return 0;
}
int aether_main(void) {
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)("/" CAP_PATH), CAP_LENGTH + 1u,
                        0, (uintptr_t)data, sizeof(data), 0) != 4) return 1;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)CAP_PATH, CAP_LENGTH,
                        (uintptr_t)"done", 4, 0, 0) != 4) return 2;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)CAP_OTHER, sizeof(CAP_OTHER) - 1u,
                        0, (uintptr_t)data, sizeof(data), 0) != -AETHER_EACCES) return 3;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)CAP_OTHER, sizeof(CAP_OTHER) - 1u,
                        (uintptr_t)"bad", 3, 0, 0) != -AETHER_EACCES) return 4;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)CAP_PATH, CAP_LENGTH,
                        (uintptr_t)CAP_OTHER, sizeof(CAP_OTHER) - 1u, 0, 0) != -AETHER_EACCES)
        return 5;
    if (aether_call2(AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)CAP_PATH, CAP_LENGTH) != -AETHER_EACCES ||
        aether_call2(AETHER_SYS_AFS_MKDIR, (uintptr_t)CAP_ROOT, sizeof(CAP_ROOT) - 1u) != -AETHER_EACCES ||
        aether_syscall6(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)"/", 1,
                        (uintptr_t)data, sizeof(data), 0, 0) != -AETHER_EACCES) return 6;
    if (aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_PATH_CAP, (uintptr_t)"cap-worker.aex", 14,
                        (uintptr_t)CAP_PATH, CAP_LENGTH, AETHER_TASK_RIGHT_AFS_READ, 0)
        != -AETHER_EACCES) return 7;
    int64_t thread = aether_thread_create(thread_probe, 0, 2);
    if (thread < 0 || aether_thread_join((uint64_t)thread) != 0) return 8;
    return 0;
}
