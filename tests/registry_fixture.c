#include "include/service_registry.h"

static bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static bool send_bytes(uint64_t peer, const char *data, size_t n) {
    for (unsigned i = 0; i < 1000; ++i) {
        int64_t result = aether_call3(AETHER_SYS_IPC_SEND, peer, (uintptr_t)data, n);
        if (result == (int64_t)n) return true;
        if (result != -AETHER_EAGAIN) return false;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return false;
}
static struct aether_registry_reply request(uint64_t parent, uint32_t op, const char *name) {
    struct aether_registry_reply reply = {0};
    for (unsigned attempt = 0; attempt < 200; ++attempt) {
        int64_t result;
        do {
            result = aether_registry_request(parent, op, name);
            if (result == -AETHER_EAGAIN) (void)aether_call0(AETHER_SYS_YIELD);
        } while (result == -AETHER_EAGAIN);
        if (result != 64) { reply.status = -100; return reply; }
        uint64_t sender = 0;
        result = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&reply,
                             sizeof(reply), (uintptr_t)&sender);
        if (result != 64 || !aether_registry_reply_valid(&reply, sender, parent, op)) {
            reply.status = -101; return reply;
        }
        if (reply.status != -AETHER_EAGAIN) return reply;
        (void)aether_call1(AETHER_SYS_WAIT_EVENT, 1);
    }
    reply.status = -102; return reply;
}
int aether_main(int argc, char **argv, uint64_t parent) {
    if (argc != 2 || !parent) return 1;
    if (equal(argv[1], "server")) {
        aether_write("AETHER REGISTRY SERVER READY\n", sizeof("AETHER REGISTRY SERVER READY\n") - 1);
        for (;;) {
            char data[64]; uint64_t sender = 0;
            int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
                (uintptr_t)data, sizeof(data), (uintptr_t)&sender);
            if (n != 4 || data[0] != 'P' || data[1] != 'I' || data[2] != 'N' || data[3] != 'G' ||
                !send_bytes(sender, "PONG", 4)) return 2;
            unsigned tries = 0;
            while (aether_call1(AETHER_SYS_IPC_PEER_ALIVE, sender) == 1 && tries++ < 500)
                (void)aether_call1(AETHER_SYS_WAIT_EVENT, 1);
            if (aether_call3(AETHER_SYS_IPC_SEND, sender, (uintptr_t)data, 4) != -AETHER_EBADF)
                return 3;
            aether_write("AETHER REGISTRY SERVER REVOKED\n", sizeof("AETHER REGISTRY SERVER REVOKED\n") - 1);
        }
    }
    if (equal(argv[1], "hold")) {
        struct aether_registry_reply first = request(parent, AETHER_REGISTRY_CONNECT, "server");
        if (first.status || !first.peer) return 11;
        aether_write("AETHER REGISTRY HOLD CONNECTED\n", sizeof("AETHER REGISTRY HOLD CONNECTED\n") - 1);
        unsigned tries = 0;
        while (aether_call1(AETHER_SYS_IPC_PEER_ALIVE, first.peer) == 1 && tries++ < 1000)
            (void)aether_call1(AETHER_SYS_WAIT_EVENT, 1);
        if (aether_call1(AETHER_SYS_IPC_PEER_ALIVE, first.peer) != -AETHER_EBADF) return 12;
        struct aether_registry_reply second = request(parent, AETHER_REGISTRY_CONNECT, "server");
        if (second.status || !second.peer || second.peer == first.peer) return 13;
        second = request(parent, AETHER_REGISTRY_DISCONNECT, "server");
        if (second.status) return 14;
        aether_write("AETHER REGISTRY HOLD RECONNECTED\n", sizeof("AETHER REGISTRY HOLD RECONNECTED\n") - 1);
        return 0;
    }
    if (!equal(argv[1], "client")) return 4;
    struct aether_registry_reply reply = request(parent, AETHER_REGISTRY_LOOKUP, "client");
    if (reply.status != -AETHER_EACCES || reply.peer) return 5;
    reply = request(parent, AETHER_REGISTRY_LOOKUP, "server");
    if (reply.status || !reply.peer) return 6;
    uint64_t peer = reply.peer;
    if (aether_call3(AETHER_SYS_IPC_SEND, peer, (uintptr_t)"X", 1) != -AETHER_EBADF) return 7;
    reply = request(parent, AETHER_REGISTRY_CONNECT, "server");
    if (reply.status || reply.peer != peer ||
        aether_call2(AETHER_SYS_IPC_REVOKE, peer, parent) != -AETHER_EBADF ||
        !send_bytes(peer, "PING", 4)) return 8;
    char data[64]; uint64_t sender = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)data, sizeof(data), (uintptr_t)&sender);
    if (n != 4 || sender != peer || data[0] != 'P' || data[1] != 'O' ||
        data[2] != 'N' || data[3] != 'G') return 9;
    reply = request(parent, AETHER_REGISTRY_DISCONNECT, "server");
    if (reply.status || aether_call3(AETHER_SYS_IPC_SEND, peer, (uintptr_t)data, 4) != -AETHER_EBADF)
        return 10;
    aether_write("AETHER REGISTRY CLIENT PASSED\n", sizeof("AETHER REGISTRY CLIENT PASSED\n") - 1);
    return 0;
}
