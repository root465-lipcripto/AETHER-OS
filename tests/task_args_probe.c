#include "include/aether.h"

static struct aether_task_args args;
static struct aether_task_file_cap cap = {"other", 5, AETHER_TASK_RIGHT_AFS_WRITE};
static const char child[] = "argchild";
static int64_t create(uint64_t rights, uintptr_t caps, uint64_t count, uintptr_t arguments) {
    return aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_ARGS, (uintptr_t)child,
                           sizeof(child) - 1u, rights, caps, count, arguments);
}
int aether_main(void) {
    if (create(0, 0, 0, 0) != -AETHER_EFAULT) return 1;
    args.count = 9;
    if (create(0, 0, 0, (uintptr_t)&args) != -AETHER_EINVAL) return 2;
    args.count = 1; args.reserved = 1;
    if (create(0, 0, 0, (uintptr_t)&args) != -AETHER_EINVAL) return 3;
    args.reserved = 0;
    for (unsigned i = 0; i < AETHER_TASK_ARG_SIZE; ++i) args.values[0][i] = 'x';
    if (create(0, 0, 0, (uintptr_t)&args) != -AETHER_EINVAL) return 4;
    args.count = AETHER_TASK_ARGS_MAX;
    for (unsigned i = 0; i < args.count; ++i) {
        for (unsigned j = 0; j < AETHER_TASK_ARG_SIZE - 1u; ++j)
            args.values[i][j] = (char)('a' + i);
        args.values[i][AETHER_TASK_ARG_SIZE - 1u] = 0;
    }
    if (create(128, 0, 0, (uintptr_t)&args) != -AETHER_EINVAL ||
        create(AETHER_TASK_RIGHT_AFS_WRITE, 0, 0, (uintptr_t)&args) != -AETHER_EPERM ||
        create(0, (uintptr_t)&cap, 1, (uintptr_t)&args) != -AETHER_EPERM ||
        aether_call1(AETHER_SYS_WAIT_EVENT, 1001) != -AETHER_EINVAL ||
        aether_call1(AETHER_SYS_WAIT_EVENT, 0) != 0) return 5;
    int64_t handle = create(0, 0, 0, (uintptr_t)&args);
    if (handle <= 0) return 6;
    int64_t event;
    do { event = aether_call1(AETHER_SYS_WAIT_EVENT, 100); } while (event == 0);
    if (event != 2 || aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)handle) != 0) return 7;
    if (aether_call1(AETHER_SYS_WAIT_EVENT, 2) != 0) return 8;
    aether_write("AETHER ARGUMENT PROBE PASSED\n", sizeof("AETHER ARGUMENT PROBE PASSED\n") - 1u);
    return 0;
}
