#include "include/aether.h"

static char buffer[32];
static __attribute__((unused)) int64_t read_path(const char *path, size_t length) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, length, 0,
                           (uintptr_t)buffer, sizeof(buffer), 0);
}
static __attribute__((unused)) int64_t list_path(const char *path, size_t length) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)path, length,
                           (uintptr_t)buffer, sizeof(buffer), 0, 0);
}
static int64_t mutate(void) {
#if AETHER_PATH_OPERATION == 1
    return aether_call2(AETHER_SYS_AFS_MKDIR, (uintptr_t)"docs/new", 8);
#elif AETHER_PATH_OPERATION == 2
    int64_t result = aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)"docs/new", 8,
                                    (uintptr_t)"value", 5, 0, 0);
    return result == 5 ? 0 : result;
#elif AETHER_PATH_OPERATION == 3
    return aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)"docs/source", 11,
                           (uintptr_t)"other/moved", 11, 0, 0);
#elif AETHER_PATH_OPERATION == 5
    return aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)"docs/tree", 9,
                           (uintptr_t)"other/tree", 10, 0, 0);
#else
    return aether_call2(AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)"docs/source", 11);
#endif
}
static int completed(void) {
#if AETHER_PATH_OPERATION == 1
    return list_path("docs/new", 8) == 0;
#elif AETHER_PATH_OPERATION == 2
    return read_path("docs/new", 8) == 5 && buffer[0] == 'v' && buffer[4] == 'e';
#elif AETHER_PATH_OPERATION == 3
    return read_path("other/moved", 11) == 7 && buffer[0] == 'p' &&
           read_path("docs/source", 11) == -AETHER_ENOENT;
#elif AETHER_PATH_OPERATION == 5
    return read_path("other/tree/sub/item", 19) == 7 && buffer[0] == 'p' &&
           list_path("docs/tree", 9) == -AETHER_ENOENT;
#else
    return read_path("docs/source", 11) == -AETHER_ENOENT;
#endif
}
int aether_main(void) {
    if (!completed()) {
        if (mutate() != -AETHER_EIO) goto failed;
        int committed = completed();
#if AETHER_PATH_FAULT_PHASE == 3
        if (committed || mutate() != 0 || !completed()) goto failed;
#else
        if (!committed) goto failed;
#endif
    }
    aether_write("AETHER PATH FAULT PASS\n", sizeof("AETHER PATH FAULT PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER PATH FAULT FAILED\n", sizeof("AETHER PATH FAULT FAILED\n") - 1);
    return 1;
}
