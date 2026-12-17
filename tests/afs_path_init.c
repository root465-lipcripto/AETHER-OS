#include "include/aether.h"

static char data[8193];
static int64_t read_path(const char *path, size_t len, uint64_t offset, size_t capacity) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, len, offset,
                           (uintptr_t)data, capacity, 0);
}
static int64_t list_path(const char *path, size_t len) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)path, len,
                           (uintptr_t)data, 4096, 0, 0);
}
static int64_t mkdir_path(const char *path, size_t len) {
    return aether_call2(AETHER_SYS_AFS_MKDIR, (uintptr_t)path, len);
}
static int64_t write_path(const char *path, size_t len, size_t size) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)path, len,
                           (uintptr_t)data, size, 0, 0);
}
static int64_t rename_path(const char *source, size_t length, const char *dest, size_t dest_length) {
    return aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)source, length,
                           (uintptr_t)dest, dest_length, 0, 0);
}
static int64_t delete_path(const char *path, size_t length) {
    return aether_call2(AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)path, length);
}
static int equal(const char *expected, size_t len) {
    for (size_t i = 0; i < len; ++i) if (data[i] != expected[i]) return 0;
    return 1;
}
static int failed_at(unsigned line) {
    char message[] = "AETHER PATH FAILED line 000\n";
    for (unsigned i = 0; i < 3; ++i) {
        message[26 - i] = (char)('0' + line % 10);
        line /= 10;
    }
    aether_write(message, sizeof(message) - 1);
    return 1;
}
#define failed() failed_at(__LINE__)
#define PATH(s) s, sizeof(s) - 1u
#define DEEP "d/d/d/d/d/d/d/d/d/d/d/d/d/d"
int aether_main(void) {
    static const char root[] = "init.aex\ndeny.aex\ndocs/\nplain.txt\n";
    if (list_path("/", 1) < (int64_t)(sizeof(root) - 1) || !equal(root, sizeof(root) - 1)) return failed();
    if (list_path("/docs", 5) != 8 || !equal("nested/\n", 8)) return failed();
    if (list_path("docs/nested", 11) < 9 || !equal("note.txt\n", 9)) return failed();
    if (read_path("/docs/nested/note.txt", 21, 4090, 4103) != 4103) return failed();
    for (size_t i = 0; i < 4103; ++i)
        if ((unsigned char)data[i] != (unsigned char)((i + 4090) * 17u + 3u)) return failed();
    if (read_path("docs", 4, 0, 0) != -21 ||
        read_path("plain.txt/child", 15, 0, 0) != -20 ||
        read_path("docs/../plain.txt", 17, 0, 0) != -AETHER_EINVAL ||
        read_path("docs//nested", 12, 0, 0) != -AETHER_EINVAL ||
        read_path("docs/bad\nname", 13, 0, 0) != -AETHER_EINVAL ||
        read_path("docs/missing", 12, 0, 0) != -AETHER_ENOENT ||
        read_path((const char *)1, 5, 0, 0) != -AETHER_EFAULT ||
        read_path("x", AETHER_AFS_PATH_MAX + 1, 0, 0) != -AETHER_E2BIG)
        return failed();
    struct aether_task_file_cap cap = {
        .name = "plain.txt", .name_length = 9, .rights = AETHER_TASK_RIGHT_AFS_READ
    };
    int64_t child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS, (uintptr_t)"deny.aex", 8,
                                   0, (uintptr_t)&cap, 1, 0);
    if (child < 0 || aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) return failed();
    int64_t made = mkdir_path("created", 7);
    if (made != 0 && made != -AETHER_EEXIST) return failed();
    made = mkdir_path("created/sub", 11);
    if (made != 0 && made != -AETHER_EEXIST) return failed();
    made = mkdir_path("docs/nested/sub", 15);
    if (made != 0 && made != -AETHER_EEXIST) return failed();
    if (mkdir_path("created", 7) != -AETHER_EEXIST ||
        mkdir_path("plain.txt/sub", 13) != -20 ||
        mkdir_path("created/../bad", 14) != -AETHER_EINVAL ||
        list_path("created", 7) != 5 || !equal("sub/\n", 5)) return failed();
    for (size_t i = 0; i < 8193; ++i) data[i] = (char)(i * 7u + 1u);
    if (write_path("created/sub/output.txt", 22, 8193) != 8193 ||
        read_path("created/sub/output.txt", 22, 0, 8193) != 8193) return failed();
    for (size_t i = 0; i < 8193; ++i)
        if ((unsigned char)data[i] != (unsigned char)(i * 7u + 1u)) return failed();
    if (write_path("created/sub/output.txt", 22, 0) != 0 ||
        read_path("created/sub/output.txt", 22, 0, 1) != 0 ||
        write_path("created/sub/output.txt", 22, 17) != 17 ||
        write_path("created", 7, 0) != -21 ||
        write_path("created/missing/file", 20, 0) != -AETHER_ENOENT ||
        write_path("created/../bad", 14, 0) != -AETHER_EINVAL) return failed();
    if (write_path("created/temp", 12, 17) != 17 ||
        rename_path("created/temp", 12, "docs/nested/moved", 17) != 0 ||
        read_path("docs/nested/moved", 17, 0, 17) != 17 ||
        rename_path("docs/nested/moved", 17, "/root-temp", 10) != 0 ||
        rename_path("/root-temp", 10, "created/temp", 12) != 0 ||
        delete_path("created/temp", 12) != 0 ||
        delete_path("created", 7) != -39 ||
        mkdir_path("created/empty", 13) != 0 ||
        rename_path("created/empty", 13, "created/renamed", 15) != 0 ||
        delete_path("created/renamed", 15) != 0) return failed();
    if (mkdir_path(PATH("created/tree")) != 0) return failed();
    if (mkdir_path(PATH("created/tree/inner")) != 0) return failed();
    if (write_path(PATH("created/tree/inner/item"), 17) != 17) return failed();
    if (rename_path(PATH("created/tree"), PATH(DEEP "/tree")) != -AETHER_EINVAL) return failed();
    if (mkdir_path(PATH("created/empty")) != 0 ||
        rename_path(PATH("created/empty"), PATH(DEEP "/empty")) != 0 ||
        rename_path(PATH(DEEP "/empty"), PATH("created/empty")) != 0 ||
        delete_path(PATH("created/empty")) != 0) return failed();
    if (rename_path(PATH("created/tree"), PATH("docs/nested/tree")) != 0) return failed();
    if (read_path(PATH("docs/nested/tree/inner/item"), 0, 17) != 17) return failed();
    if (rename_path(PATH("docs/nested/tree"), PATH("docs/nested/tree/inner/loop")) != -AETHER_EINVAL)
        return failed();
    if (rename_path(PATH("docs/nested/tree"), PATH("created/tree")) != 0) return failed();
    if (delete_path(PATH("created/tree/inner/item")) != 0) return failed();
    if (delete_path(PATH("created/tree/inner")) != 0) return failed();
    if (delete_path(PATH("created/tree")) != 0) return failed();
    /* Legacy root operations must coexist with directory inodes. */
    if (aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"new.txt", 7,
                        (uintptr_t)"new", 3, 0, 0) != 3 ||
        aether_call2(AETHER_SYS_AFS_DELETE, (uintptr_t)"new.txt", 7) != 0 ||
        read_path("docs/nested/note.txt", 20, 8192, 1) != 1 ||
        (unsigned char)data[0] != (unsigned char)(8192u * 17u + 3u)) return failed();
    aether_write("AETHER PATH PASS\n", sizeof("AETHER PATH PASS\n") - 1);
    return 0;
}
