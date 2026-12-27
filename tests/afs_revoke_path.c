#include "include/aether.h"

static char data[8];
static int fail(int code) {
    aether_write("AETHER AFS REVOCATION FAILED\n",
                 sizeof("AETHER AFS REVOCATION FAILED\n") - 1u);
    return code;
}

int aether_main(void) {
    register uint64_t parent __asm__("r12");
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ,
            (uintptr_t)"docs/payload.bin", 16, 0, (uintptr_t)data, sizeof(data), 0) != 4 ||
        data[0] != 's') return fail(1);
    uint64_t ready = 1;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&ready,
                     sizeof(ready)) != sizeof(ready)) return fail(2);
    if (aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&ready,
                     sizeof(ready)) != sizeof(ready) || ready != 2) return fail(3);
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ,
            (uintptr_t)"docs/payload.bin", 16, 0, (uintptr_t)data, sizeof(data), 0) != 4 ||
        data[0] != 's') return fail(4);
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&ready,
                     sizeof(ready)) != sizeof(ready) ||
        aether_call2(AETHER_SYS_IPC_RECEIVE_BLOCKING, (uintptr_t)&ready,
                     sizeof(ready)) != sizeof(ready) || ready != 1) return fail(5);
    int64_t access = aether_syscall6(AETHER_SYS_AFS_PATH_READ,
        (uintptr_t)"docs/payload.bin", 16, 0, (uintptr_t)data, sizeof(data), 0);
    uint64_t result = access == -AETHER_EACCES ? 0 : 4;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&result,
                     sizeof(result)) != sizeof(result)) return fail(6);
    return (int64_t)result;
}
