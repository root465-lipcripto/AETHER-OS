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
    uint64_t release = 1;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) ||
        aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) || release != 2)
        return fail(2);
    if (aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11, 0,
                        (uintptr_t)data, sizeof(data), 0) != 4 || data[0] != 's')
        return fail(3);
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) ||
        aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&release,
                     sizeof(release)) != sizeof(release) || release != 1)
        return fail(4);
    int64_t access = aether_syscall6(AETHER_SYS_AFS_READ,
        (uintptr_t)"payload.bin", 11, 0, (uintptr_t)data, sizeof(data), 0);
    uint64_t result = access == -AETHER_EACCES ? 0 : 3;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&result,
                     sizeof(result)) != sizeof(result)) return fail(5);
    return (int64_t)result;
}
