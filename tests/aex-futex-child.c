#include "include/aether.h"

uint64_t aether_main(uint64_t argc, char **argv, uint64_t parent) {
    (void)argc;
    (void)argv;
    uint32_t *page = aether_memory_map(1);
    if (!page) return 1;
    __atomic_store_n(page, 7u, __ATOMIC_RELEASE);
    uint64_t address = (uintptr_t)page;
    if (aether_call3(AETHER_SYS_IPC_SEND, parent, (uintptr_t)&address, sizeof(address)) !=
        sizeof(address)) return 1;
    (void)aether_futex_wait(page, 7);
    return 1;
}
