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
    return 0;
}
