#include "include/aether.h"

static char data[8];
static int fail(int code) {
    aether_write("AETHER AFS REVOCATION FAILED\n",
                 sizeof("AETHER AFS REVOCATION FAILED\n") - 1u);
    return code;
}

int aether_main(void) {
    register uint64_t parent __asm__("r12");
    if (aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11, 0,
                        (uintptr_t)data, sizeof(data), 0) != 4 || data[0] != 's')
        return fail(1);
    int64_t net = aether_syscall6(AETHER_SYS_NET_GET_MAC,
        (uintptr_t)data, 0, 0, 0, 0, 0);
    if (net != 0 && net != -AETHER_ENODEV) return fail(2);

    struct aether_task_file_cap cap = {
        .name = "payload.bin", .name_length = 11,
        .rights = AETHER_TASK_RIGHT_AFS_READ
    };
    int64_t grandchild = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"afs-revoke-grand.aex", 20, 0, (uintptr_t)&cap, 1, 0);
    if (grandchild <= 0) return fail(3);
    if (aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, (uint64_t)grandchild,
                     AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_WRITE)
        != -AETHER_EPERM) return fail(4);
    int64_t path_child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_PATH_CAP,
        (uintptr_t)"afs-revoke-path.aex", 19, (uintptr_t)"docs/payload.bin", 16,
        AETHER_TASK_RIGHT_AFS_READ, 0);
    if (path_child <= 0) return fail(5);
    uint64_t ready = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&ready,
                         sizeof(ready)) != sizeof(ready) || ready != 1)
            return fail(6);
    uint64_t probe = 2;
    if (aether_call3(AETHER_SYS_IPC_SEND, (uint64_t)grandchild,
                     (uintptr_t)&probe, sizeof(probe)) != sizeof(probe) ||
        aether_call3(AETHER_SYS_IPC_SEND, (uint64_t)path_child,
                     (uintptr_t)&probe, sizeof(probe)) != sizeof(probe))
        return fail(7);
    for (unsigned i = 0; i < 2; ++i)
        if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&ready,
                         sizeof(ready)) != sizeof(ready) || ready != 2)
            return fail(8);

    uint64_t handles[2] = {(uint64_t)grandchild, (uint64_t)path_child};
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)handles,
                     sizeof(handles)) != sizeof(handles)) return fail(9);
    uint64_t release = 0;
    if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) || release != 2) return fail(10);
    int64_t net_after = aether_syscall6(AETHER_SYS_NET_GET_MAC, (uintptr_t)data, 0,
                                        0, 0, 0, 0);
    if (aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11, 0,
                        (uintptr_t)data, sizeof(data), 0) != 4 ||
        (net_after != 0 && net_after != -AETHER_ENODEV))
        return fail(11);
    uint64_t intact = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&intact,
                     sizeof(intact)) != sizeof(intact)) return fail(12);
    if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) || release != 1) return fail(13);
    if (aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11, 0,
                        (uintptr_t)data, sizeof(data), 0) != -AETHER_EACCES)
        return fail(14);
    if (aether_syscall6(AETHER_SYS_NET_GET_MAC, (uintptr_t)data, 0,
                        0, 0, 0, 0) != -AETHER_EACCES) return fail(15);

    if (aether_call3(AETHER_SYS_IPC_SEND, (uint64_t)grandchild,
                     (uintptr_t)&release, sizeof(release)) != sizeof(release) ||
        aether_call3(AETHER_SYS_IPC_SEND, (uint64_t)path_child,
                     (uintptr_t)&release, sizeof(release)) != sizeof(release))
        return fail(16);
    for (unsigned i = 0; i < 2; ++i) {
        uint64_t result = 1;
        if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&result,
            sizeof(result)) != sizeof(result) || result != 0)
            return fail(17);
    }
    if (aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)grandchild) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)path_child) != 0)
        return fail(18);
    return 0;
}
