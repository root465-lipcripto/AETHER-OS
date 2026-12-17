#include "include/aether.h"

static uint8_t data[8193];

int aether_main(void) {
    uint8_t command = 0;
    uint64_t parent = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&command, 1,
                     (uintptr_t)&parent) != 1 || !parent) return 1;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&command, 1) != 1) return 2;
    if (command & 0x80u) {
        int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11,
                                    0, (uintptr_t)data, sizeof(data), 0);
        if (n != sizeof(data)) return 3;
        for (unsigned i = 0; i < sizeof(data); ++i)
            if (data[i] != (uint8_t)(i * 13u + (command & 0x7fu))) return 4;
        return 0;
    }
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 13u + command);
    int64_t n = aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"payload.bin", 11,
                                (uintptr_t)data, sizeof(data), 0, 0);
    return n == sizeof(data) ? 0 : 5;
}
