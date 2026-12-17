#include "include/aether.h"

int aether_main(void) {
    int64_t mac = aether_call1(AETHER_SYS_NET_GET_MAC, 1);
    int64_t send = aether_call2(AETHER_SYS_NET_FRAME_SEND, 1, 14);
    int64_t receive = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, 1, 14, 1);
    int64_t wait = aether_call1(AETHER_SYS_NET_WAIT, 1);
    static const char name[] = "netprobe.aex";
    int64_t delegate = aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,
        (uintptr_t)name, sizeof(name) - 1, AETHER_SYS_TASK_RIGHT_NET, 0, 0, 0);
    if (mac != -AETHER_EACCES || send != -AETHER_EACCES ||
        receive != -AETHER_EACCES || wait != -AETHER_EACCES || delegate != -AETHER_EPERM) {
        aether_write("AETHER NET CAPABILITY DENIAL FAILED\n", 36);
        aether_exit(1);
    }
    aether_write("AETHER NET CAPABILITY DENIAL PASS\n", 34);
    aether_exit(0);
    return 0;
}
