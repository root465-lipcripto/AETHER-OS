#include "include/aether.h"

static struct aether_task_args args;
static struct aether_task_file_cap cap = {"other", 5, AETHER_TASK_RIGHT_AFS_WRITE};
static const char child[] = "argchild";
static int64_t create(uint64_t rights, uintptr_t caps, uint64_t count, uintptr_t arguments) {
    return aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_ARGS, (uintptr_t)child,
                           sizeof(child) - 1u, rights, caps, count, arguments);
}
int aether_main(void) {
    struct aether_task_child_info children[AETHER_TASK_CHILDREN_MAX] = {{0}};
    if (aether_call2(AETHER_SYS_TASK_CHILDREN, 0, 0) != 0 ||
        aether_call2(AETHER_SYS_TASK_CHILDREN, (uintptr_t)children,
                     AETHER_TASK_CHILDREN_MAX + 1u) != -AETHER_EINVAL) return 1;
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
    if (aether_call2(AETHER_SYS_TASK_CHILDREN, 0, 0) != -AETHER_E2BIG ||
        aether_call2(AETHER_SYS_TASK_CHILDREN, 1, AETHER_TASK_CHILDREN_MAX) != -AETHER_EFAULT)
        return 9;
    int64_t count = aether_call2(AETHER_SYS_TASK_CHILDREN, (uintptr_t)children,
                                 AETHER_TASK_CHILDREN_MAX);
    if (count != 1 || children[0].handle != (uint64_t)handle || children[0].reserved ||
        children[0].state < AETHER_TASK_STATUS_READY ||
        children[0].state > AETHER_TASK_STATUS_EXITED) return 10;
    int64_t event;
    do { event = aether_call1(AETHER_SYS_WAIT_EVENT, 100); } while (event == 0);
    if (event != 2) return 7;
    count = aether_call2(AETHER_SYS_TASK_CHILDREN, (uintptr_t)children,
                         AETHER_TASK_CHILDREN_MAX);
    if (count != 1 || children[0].handle != (uint64_t)handle ||
        children[0].state != AETHER_TASK_STATUS_EXITED || children[0].exit_status != 0)
        return 11;
    if (aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)handle) != 0 ||
        aether_call2(AETHER_SYS_TASK_CHILDREN, (uintptr_t)children,
                     AETHER_TASK_CHILDREN_MAX) != 0) return 12;
    if (aether_call1(AETHER_SYS_WAIT_EVENT, 2) != 0) return 8;
    aether_write("AETHER ARGUMENT PROBE PASSED\n", sizeof("AETHER ARGUMENT PROBE PASSED\n") - 1u);
    return 0;
}
