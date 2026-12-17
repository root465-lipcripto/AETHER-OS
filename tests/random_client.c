#include "include/aether.h"
#include "include/tcp_protocol.h"
#include "dns.h"

static uint8_t first[AETHER_RANDOM_MAX], second[AETHER_RANDOM_MAX];
static uint8_t message[3], reply[8];
static int exchange(size_t length, uint8_t operation, uint8_t status, uint64_t service) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)message, length) != (int64_t)length)
        return 0;
    return aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)reply, sizeof(reply),
                        (uintptr_t)&sender) == 2 &&
           sender == service && reply[0] == operation && reply[1] == status;
}
int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    uint32_t a = 0, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    bool available = false;
    if (a >= 1) {
        a = 1;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
        available = (c & (1u << 30)) != 0;
    }
    if (aether_call2(AETHER_SYS_RANDOM, 0, 0) != 0 ||
        aether_call2(AETHER_SYS_RANDOM, (uintptr_t)first, AETHER_RANDOM_MAX + 1) != -AETHER_E2BIG ||
        aether_call2(AETHER_SYS_RANDOM, 1, 1) != -AETHER_EFAULT) return 1;
    for (unsigned i = 0; i < sizeof(first); ++i) first[i] = 0xa5;
    int64_t result = aether_call2(AETHER_SYS_RANDOM, (uintptr_t)first, sizeof(first));
    if (available) {
        if (result != sizeof(first) ||
            aether_call2(AETHER_SYS_RANDOM, (uintptr_t)second, sizeof(second)) != sizeof(second)) return 1;
        bool different = false;
        for (unsigned i = 0; i < sizeof(first); ++i) different |= first[i] != second[i];
        if (!different) return 1;
    } else {
        if (result != -AETHER_ENODEV) return 1;
        for (unsigned i = 0; i < sizeof(first); ++i) if (first[i] != 0xa5) return 1;
        struct aether_dns_answers answers;
        if (aether_dns_resolve_aaaa_system(service, "example.test", 100, &answers, 0) !=
            AETHER_DNS_NO_ENTROPY) return 1;
    }
    message[0] = AETHER_TCP_LISTEN_REQUEST; message[1] = 0x9c; message[2] = 0x41;
    if (!exchange(3, AETHER_TCP_LISTEN_RESULT, available ? AETHER_TCP_OK : AETHER_TCP_NO_ENTROPY, service))
        return 1;
    if (available) {
        message[0] = AETHER_TCP_CLOSE;
        if (!exchange(1, AETHER_TCP_CLOSE_RESULT, AETHER_TCP_OK, service)) return 1;
        message[0] = AETHER_TCP_RELEASE;
        if (!exchange(1, AETHER_TCP_RELEASE_RESULT, AETHER_TCP_OK, service)) return 1;
    }
    aether_write("AETHER RANDOM CLIENT PASS\n", sizeof("AETHER RANDOM CLIENT PASS\n") - 1);
    return 0;
}
