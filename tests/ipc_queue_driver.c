#include "include/aether.h"

static int64_t spawn(const char *mode) {
    static struct aether_task_args args;
    args.count = 1;
    size_t n = 0;
    while (mode[n] && n + 1u < AETHER_TASK_ARG_SIZE) { args.values[0][n] = mode[n]; ++n; }
    args.values[0][n] = 0;
    return aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_ARGS, (uintptr_t)"queue-worker", 12,
                           0, 0, 0, (uintptr_t)&args);
}
static bool wait_state(uint64_t handle, int64_t state) {
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 500u) {
        if (aether_call1(AETHER_SYS_TASK_STATUS, handle) == state) return true;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return false;
}
static int receive_byte(uint64_t expected_sender, uint8_t value) {
    uint8_t byte = 255; uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&byte, 1,
                             (uintptr_t)&sender);
    return n == 1 && sender == expected_sender && byte == value;
}
static int run(void) {
    int64_t producer = spawn("parent-send");
    if (producer <= 0 || !wait_state((uint64_t)producer, 3)) return 1;
    uint8_t byte = 0; uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)&byte, 0,
                     (uintptr_t)&sender) != -AETHER_E2BIG) return 2;
    for (uint8_t i = 0; i <= AETHER_IPC_QUEUE_CAPACITY; ++i)
        if (!receive_byte((uint64_t)producer, i)) return 3;
    if (aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)producer) != 0) return 4;
    for (unsigned revoke = 0; revoke < 2; ++revoke) {
        int64_t sink = spawn("sink"); producer = spawn("sink-send");
        if (sink <= 0 || producer <= 0 ||
            aether_call2(AETHER_SYS_IPC_GRANT, (uint64_t)producer, (uint64_t)sink) != 0 ||
            aether_call3(AETHER_SYS_IPC_SEND, (uint64_t)producer, (uintptr_t)&sink, 8) != 8 ||
            !wait_state((uint64_t)producer, 3)) return 5;
        if (revoke) {
            if (aether_call2(AETHER_SYS_IPC_REVOKE, (uint64_t)producer, (uint64_t)sink) != 0) return 6;
        } else if (aether_call1(AETHER_SYS_TASK_TERMINATE, (uint64_t)sink) != 0) return 7;
        if (aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)producer) != 0) return 8;
        if (revoke && aether_call1(AETHER_SYS_TASK_TERMINATE, (uint64_t)sink) != 0) return 9;
        (void)aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)sink);
    }
    int64_t a = spawn("burst"), b = spawn("burst");
    if (a <= 0 || b <= 0 || !wait_state((uint64_t)a, AETHER_TASK_STATUS_EXITED) ||
        !wait_state((uint64_t)b, AETHER_TASK_STATUS_EXITED)) return 10;
    uint8_t counts[2] = {0};
    for (unsigned i = 0; i < 8; ++i) {
        sender = 0; byte = 255;
        if (aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)&byte, 1,
                         (uintptr_t)&sender) != 1) return 11;
        unsigned which = sender == (uint64_t)a ? 0 : sender == (uint64_t)b ? 1 : 2;
        if (which == 2 || byte != counts[which]++) return 12;
    }
    if (counts[0] != 4 || counts[1] != 4 || aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)a) ||
        aether_call1(AETHER_SYS_TASK_WAIT, (uint64_t)b)) return 13;
    return 0;
}
int aether_main(void) {
    int result = run();
    if (result) {
        char code[2] = {(char)('A' + result), '\n'};
        aether_write("AETHER IPC QUEUE FAILED ", sizeof("AETHER IPC QUEUE FAILED ") - 1);
        aether_write(code, sizeof(code));
    } else aether_write("AETHER IPC QUEUE PASSED\n", sizeof("AETHER IPC QUEUE PASSED\n") - 1);
    return result;
}
