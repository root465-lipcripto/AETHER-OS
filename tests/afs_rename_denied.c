#include "include/aether.h"

static int64_t rename_file(const char *from, uint64_t from_len,
                           const char *to, uint64_t to_len) {
    return aether_syscall6(AETHER_SYS_AFS_RENAME, (uintptr_t)from, from_len,
                           (uintptr_t)to, to_len, 0, 0);
}

int aether_main(void) {
    if (rename_file("source.txt", 10, "forbidden.txt", 13) != -AETHER_EACCES)
        return 1;
    if (rename_file("forbidden.txt", 13, "source.txt", 10) != -AETHER_EACCES)
        return 2;
    if (aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"source.txt", 10,
                        (uintptr_t)"x", 1, 0, 0) != -AETHER_EACCES)
        return 3;
#ifndef AETHER_RENAME_NO_ROUNDTRIP
    if (rename_file("source.txt", 10, "allowed.txt", 11) != 0 ||
        rename_file("allowed.txt", 11, "source.txt", 10) != 0)
        return 4;
#endif
    return 0;
}
