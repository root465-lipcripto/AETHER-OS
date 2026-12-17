#include "include/aether.h"

static int64_t read_file(const char *name, size_t length) {
    static char data[7];
    return aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, length, 0,
                           (uintptr_t)data, sizeof(data), 0);
}
static int64_t remove_file(const char *name, size_t length) {
    return aether_call2(AETHER_SYS_AFS_DELETE, (uintptr_t)name, length);
}
static int failed(void) {
    aether_write("AETHER DELETE FAILED\n", sizeof("AETHER DELETE FAILED\n") - 1);
    return 1;
}
int aether_main(void) {
    if (read_file("replacement.txt", 15) == 7) {
        if (read_file("source.txt", 10) != -AETHER_ENOENT ||
            read_file("empty", 5) != -AETHER_ENOENT || read_file("occupied.txt", 12) != 7)
            return failed();
        aether_write("AETHER DELETE PERSISTED\n", sizeof("AETHER DELETE PERSISTED\n") - 1);
        return 0;
    }
    struct aether_task_file_cap cap = {
        .name = "source.txt", .name_length = 10, .rights = AETHER_TASK_RIGHT_AFS_DELETE
    };
    int64_t child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"deny.aex", 8, 0, (uintptr_t)&cap, 1, 0);
    if (child < 0 || aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)child) != 0 ||
        remove_file("missing", 7) != -AETHER_ENOENT ||
        remove_file("../bad", 6) != -AETHER_EINVAL ||
        remove_file((const char *)1, 10) != -AETHER_EFAULT) return failed();
#ifdef AETHER_DELETE_FAULT_PHASE
    if (remove_file("source.txt", 10) != -AETHER_EIO) return failed();
#if AETHER_DELETE_FAULT_PHASE == 3
    if (read_file("source.txt", 10) != 7 || remove_file("source.txt", 10) != 0)
        return failed();
#elif AETHER_DELETE_FAULT_PHASE == 7
    if (read_file("source.txt", 10) != -AETHER_ENOENT) return failed();
#else
#error Unsupported delete fault phase
#endif
#else
    if (remove_file("source.txt", 10) != 0) return failed();
#endif
    if (remove_file("source.txt", 10) != -AETHER_ENOENT ||
        remove_file("empty", 5) != 0 || read_file("occupied.txt", 12) != 7 ||
        aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"replacement.txt", 15,
                         (uintptr_t)"payload", 7, 0, 0) != 7) return failed();
    aether_write("AETHER DELETE PASS\n", sizeof("AETHER DELETE PASS\n") - 1);
    return 0;
}
