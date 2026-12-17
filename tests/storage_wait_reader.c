#include "include/aether.h"

static uint8_t data[8192];

int aether_main(void) {
#ifdef STORAGE_WAIT_GATE
    uint8_t gate = 0;
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&gate, 1,
                     (uintptr_t)&sender) != 1 || gate != 1) return 14;
#endif
    static const char name[] = "payload.bin";
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name) - 1,
                                0, (uintptr_t)data, sizeof(data), 0);
    if (n == -AETHER_EAGAIN) return 11;
    if (n != sizeof(data)) return 12;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 13u + (i / 4096u) * 29u + 7u)) return 13;
    aether_write("AETHER STORAGE READER PASS\n", sizeof("AETHER STORAGE READER PASS\n") - 1);
    return 0;
}
