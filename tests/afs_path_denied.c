#include "include/aether.h"

int aether_main(void) {
    char buffer[32];
    if (aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)"docs/nested/note.txt", 20,
                        0, (uintptr_t)buffer, sizeof(buffer), 0) != -AETHER_EACCES)
        return 1;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)"/", 1,
                        (uintptr_t)buffer, sizeof(buffer), 0, 0) != -AETHER_EACCES)
        return 2;
    if (aether_call2(AETHER_SYS_AFS_MKDIR, (uintptr_t)"docs/new", 8) != -AETHER_EACCES)
        return 4;
    if (aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)"docs/new", 8,
                        (uintptr_t)buffer, 1, 0, 0) != -AETHER_EACCES)
        return 5;
    if (aether_call2(AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)"plain.txt", 9) != -AETHER_EACCES ||
        aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)"plain.txt", 9,
                        (uintptr_t)"other", 5, 0, 0) != -AETHER_EACCES)
        return 6;
    if (aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"plain.txt", 9, 0,
                        (uintptr_t)buffer, sizeof(buffer), 0) != 5)
        return 3;
    return 0;
}
