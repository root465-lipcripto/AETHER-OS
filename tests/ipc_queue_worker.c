#include "include/aether.h"

static bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
int aether_main(int argc, char **argv, uint64_t parent) {
    if (argc != 2 || !parent) return 1;
    if (equal(argv[1], "sink")) {
        for (;;) (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (equal(argv[1], "burst")) {
        for (uint8_t i = 0; i < 4; ++i)
            if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&i, 1) != 1) return 2;
        return 0;
    }
    uint64_t target = parent;
    if (equal(argv[1], "sink-send")) {
        uint64_t sender = 0;
        if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&target,
                         sizeof(target), (uintptr_t)&sender) != 8 || sender != parent) return 3;
    } else if (!equal(argv[1], "parent-send")) return 4;
    for (uint8_t i = 0; i < AETHER_IPC_QUEUE_CAPACITY; ++i)
        if (aether_call3(AETHER_SYS_IPC_SEND, target, (uintptr_t)&i, 1) != 1) return 5;
    uint8_t last = AETHER_IPC_QUEUE_CAPACITY;
    if (aether_call3(AETHER_SYS_IPC_SEND, target, (uintptr_t)&last, 1) != -AETHER_EAGAIN) return 6;
    int64_t sent = aether_call3(AETHER_SYS_IPC_SEND_BLOCKING, target, (uintptr_t)&last, 1);
    if (equal(argv[1], "sink-send")) return sent == -AETHER_EBADF ? 0 : 7;
    return sent == 1 ? 0 : 8;
}
