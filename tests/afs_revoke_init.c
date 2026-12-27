#include "include/aether.h"

static int fail(int code) {
    aether_write("AETHER AFS REVOCATION FAILED\n",
                 sizeof("AETHER AFS REVOCATION FAILED\n") - 1u);
    return code;
}

int aether_main(void) {
    int64_t child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
        (uintptr_t)"afs-revoke-child.aex", 20,
        AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_EXECUTE |
            AETHER_TASK_RIGHT_NET, 0, 0, 0);
    if (child <= 0) return fail(1);
    uint64_t descendants[2] = {0};
    if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)descendants,
                     sizeof(descendants)) != sizeof(descendants) ||
        !descendants[0] || !descendants[1]) return fail(2);

    if (aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, child, 0) != -AETHER_EINVAL ||
        aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, child, 0x80000000u) != -AETHER_EINVAL ||
        aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, 0,
                     AETHER_TASK_RIGHT_AFS_READ) != -AETHER_EBADF ||
        aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, descendants[0],
                     AETHER_TASK_RIGHT_AFS_READ) != -AETHER_EBADF)
        return fail(3);

    if (aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, child,
                     AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_WRITE)
        != -AETHER_EACCES) return fail(4);
    uint64_t probe = 2;
    if (aether_call3(AETHER_SYS_IPC_SEND, child, (uintptr_t)&probe,
                     sizeof(probe)) != sizeof(probe)) return fail(5);
    uint64_t intact = 1;
    if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&intact,
                     sizeof(intact)) != sizeof(intact) || intact != 0)
        return fail(6);

    if (aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, child,
                     AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_NET) != 0)
        return fail(7);
    uint64_t release = 1;
    if (aether_call3(AETHER_SYS_IPC_SEND, child, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release)) return fail(8);
    if (aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) return fail(9);
    aether_write("AETHER AFS REVOCATION PASS\n",
                 sizeof("AETHER AFS REVOCATION PASS\n") - 1u);
    return 0;
}
