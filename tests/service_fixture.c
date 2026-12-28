#include "include/aether.h"

static bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
int aether_main(int argc, char **argv, uint64_t parent) {
    if (!parent || argc != 3 || !argv || !argv[0] || !argv[1] || !argv[2] ||
        argv[3] || !equal(argv[2], "alpha beta")) return 90;
    if (aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_ARGS, (uintptr_t)argv[0], 1,
                        0, 0, 0, 0) != -AETHER_EACCES) return 91;
    char byte = 0;
    size_t name_length = 0;
    while (argv[0][name_length]) ++name_length;
    int64_t read = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)argv[0], name_length, 0,
                                   (uintptr_t)&byte, 1, 0);
    if (read != (equal(argv[1], "once") ? 1 : -AETHER_EACCES)) return 93;
    uint8_t mac[6];
    int64_t network = aether_call1(AETHER_SYS_NET_GET_MAC, (uintptr_t)mac);
    bool scoped = equal(argv[1], "scoped");
    if (network != ((equal(argv[1], "pulse") || scoped) ? -AETHER_ENODEV : -AETHER_EACCES)) return 94;
    if (!equal(argv[0], "fixture")) return 95;
    if (scoped) {
        static const char protected_name[] = "ipv6-iid.key";
        static const char sibling_name[] = "neighbor.key";
        uint8_t secret[32];
        int64_t protected_read = aether_syscall6(AETHER_SYS_AFS_READ,
            (uintptr_t)protected_name, sizeof(protected_name) - 1u, 0,
            (uintptr_t)secret, sizeof(secret), 0);
        int64_t sibling_read = aether_syscall6(AETHER_SYS_AFS_READ,
            (uintptr_t)sibling_name, sizeof(sibling_name) - 1u, 0,
            (uintptr_t)secret, sizeof(secret), 0);
        int64_t protected_write = aether_syscall6(AETHER_SYS_AFS_WRITE,
            (uintptr_t)protected_name, sizeof(protected_name) - 1u,
            (uintptr_t)secret, sizeof(secret), 0, 0);
        uint8_t listing[128];
        int64_t list_result = aether_call2(AETHER_SYS_AFS_LIST,
            (uintptr_t)listing, sizeof(listing));
        uint8_t aggregate = 0;
        for (unsigned i = 0; i < sizeof(secret); ++i) aggregate |= secret[i];
        if (protected_read != (int64_t)sizeof(secret) || sibling_read != -AETHER_EACCES ||
            protected_write != -AETHER_EACCES || list_result != -AETHER_EACCES) return 96;
        if (aggregate == 0) return 97;
        aether_write("AETHER FIXTURE SCOPED CAP PASSED\n",
                     sizeof("AETHER FIXTURE SCOPED CAP PASSED\n") - 1u);
        return 0;
    }
    if (equal(argv[1], "fail")) {
        aether_write("AETHER FIXTURE FAILURE\n", sizeof("AETHER FIXTURE FAILURE\n") - 1u);
        return 7;
    }
    if (equal(argv[1], "once")) {
        aether_write("AETHER FIXTURE ONCE\n", sizeof("AETHER FIXTURE ONCE\n") - 1u);
        return 0;
    }
    if (equal(argv[1], "pulse")) {
        aether_write("AETHER FIXTURE PULSE\n", sizeof("AETHER FIXTURE PULSE\n") - 1u);
        return 0;
    }
    if (equal(argv[1], "worker")) {
        aether_write("AETHER FIXTURE WORKER\n", sizeof("AETHER FIXTURE WORKER\n") - 1u);
        for (;;) (void)aether_call1(AETHER_SYS_WAIT_EVENT, 1000);
    }
    return 92;
}
