#include "include/aether.h"

static int64_t rename_file(const char *from, uint64_t from_len,
                           const char *to, uint64_t to_len) {
    return aether_syscall6(AETHER_SYS_AFS_RENAME, (uintptr_t)from, from_len,
                           (uintptr_t)to, to_len, 0, 0);
}

static int matches(const char *name, uint64_t length) {
    static char data[7];
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, length, 0,
                                (uintptr_t)data, sizeof(data), 0);
    const char expected[] = "payload";
    if (n != sizeof(data)) return 0;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != expected[i]) return 0;
    return 1;
}

static int failed(void) {
    aether_write("AETHER RENAME FAILED\n", sizeof("AETHER RENAME FAILED\n") - 1);
    return 1;
}

int aether_main(void) {
    if (matches("moved.txt", 9)) {
        if (!matches("occupied.txt", 12)) return failed();
        if (rename_file("source.txt", 10, "other", 5) != -AETHER_ENOENT)
            return failed();
        aether_write("AETHER RENAME PERSISTED\n", sizeof("AETHER RENAME PERSISTED\n") - 1);
        return 0;
    }
    if (!matches("source.txt", 10) || !matches("occupied.txt", 12)) return failed();
    struct aether_task_file_cap caps[] = {
        {.name = "source.txt", .name_length = 10, .rights = AETHER_TASK_RIGHT_AFS_RENAME},
        {.name = "allowed.txt", .name_length = 11, .rights = AETHER_TASK_RIGHT_AFS_RENAME}
    };
    int64_t child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)"deny.aex", 8, 0, (uintptr_t)caps, 2, 0);
    if (child < 0 || aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)child) != 0)
        return failed();
    if (rename_file("source.txt", 10, "occupied.txt", 12) != -AETHER_EEXIST ||
        rename_file("source.txt", 10, "source.txt", 10) != -AETHER_EEXIST ||
        rename_file("missing", 7, "moved.txt", 9) != -AETHER_ENOENT ||
        rename_file("source.txt", 10, "../bad", 6) != -AETHER_EINVAL ||
        rename_file((const char *)1, 10, "moved.txt", 9) != -AETHER_EFAULT)
        return failed();
#ifdef AETHER_RENAME_FAULT_PHASE
    if (rename_file("source.txt", 10, "moved.txt", 9) != -AETHER_EIO)
        return failed();
#if AETHER_RENAME_FAULT_PHASE == 3
    /* No prepared header was submitted. A retry must perform the rename. */
    if (!matches("source.txt", 10) ||
        rename_file("source.txt", 10, "moved.txt", 9) != 0) return failed();
#elif AETHER_RENAME_FAULT_PHASE == 7
    /* A prepared header exists. The next AFS call must replay it. */
    if (!matches("moved.txt", 9)) return failed();
#else
#error Unsupported rename fault phase
#endif
#else
    if (rename_file("source.txt", 10, "moved.txt", 9) != 0)
        return failed();
#endif
    if (!matches("moved.txt", 9) || !matches("occupied.txt", 12) ||
        matches("source.txt", 10)) return failed();
    aether_write("AETHER RENAME PASS\n", sizeof("AETHER RENAME PASS\n") - 1);
    return 0;
}
