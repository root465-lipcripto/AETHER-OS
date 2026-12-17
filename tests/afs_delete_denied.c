#include "include/aether.h"

int aether_main(void) {
    if (aether_call2(AETHER_SYS_AFS_DELETE, (uintptr_t)"occupied.txt", 12) != -AETHER_EACCES)
        return 1;
    if (aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"source.txt", 10,
                        (uintptr_t)"x", 1, 0, 0) != -AETHER_EACCES)
        return 2;
    return 0;
}
