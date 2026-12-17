#include "include/aether.h"
#include "afs_path_cap_fixture.h"

static int64_t create(const char *path, size_t length, uint64_t rights) {
    return aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_PATH_CAP, (uintptr_t)"cap-worker.aex", 14,
                           (uintptr_t)path, length, rights, 0);
}
int aether_main(void) {
    if (create("docs/../bad", 11, AETHER_TASK_RIGHT_AFS_READ) != -AETHER_EINVAL ||
        create(CAP_PATH, CAP_LENGTH, AETHER_TASK_RIGHT_AFS_EXECUTE) != -AETHER_EINVAL ||
        create(CAP_PATH, CAP_LENGTH, 0) != -AETHER_EINVAL ||
        create((const char *)1, 5, AETHER_TASK_RIGHT_AFS_READ) != -AETHER_EFAULT) return 1;
    int64_t child = create("/" CAP_PATH, CAP_LENGTH + 1u,
                           AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_WRITE);
    if (child < 0 || aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) {
        aether_write("AETHER PATH CAP FAILED\n", sizeof("AETHER PATH CAP FAILED\n") - 1);
        return 2;
    }
    struct aether_task_file_cap caps[2] = {
        {.name = "cap-delegate.aex", .name_length = 16, .rights = AETHER_TASK_RIGHT_AFS_EXECUTE},
        {.name = "plain.txt", .name_length = 9, .rights = AETHER_TASK_RIGHT_AFS_READ}
    };
    child = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS, (uintptr_t)"cap-delegate.aex", 16,
                            0, (uintptr_t)caps, 2, 0);
    if (child < 0 || aether_call1(AETHER_SYS_TASK_WAIT, child) != 0) {
        aether_write("AETHER PATH CAP FAILED\n", sizeof("AETHER PATH CAP FAILED\n") - 1);
        return 3;
    }
    aether_write("AETHER PATH CAP PASS\n", sizeof("AETHER PATH CAP PASS\n") - 1);
    return 0;
}
