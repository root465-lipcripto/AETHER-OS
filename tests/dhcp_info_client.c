#include "include/aether.h"
#include "include/router_protocol.h"

static int fail(unsigned code) {
    static const char prefix[] = "AETHER DHCP INFO FAIL ";
    char line[] = "0\n";
    line[0] = (char)('0' + code);
    aether_write(prefix, sizeof(prefix) - 1);
    aether_write(line, sizeof(line) - 1);
    return (int)code;
}

static int query(uint64_t service, unsigned kind, uint8_t *reply) {
    uint8_t request[3] = {AETHER_ROUTER_QUERY, (uint8_t)kind, 0};
    uint64_t sender = 0;
    int64_t sent;
    do {
        sent = aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request));
        if (sent == -AETHER_EAGAIN) (void)aether_call0(AETHER_SYS_YIELD);
    } while (sent == -AETHER_EAGAIN);
    if (sent != sizeof(request)) return -1;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
                             (uintptr_t)reply, sizeof(struct aether_router_result), (uintptr_t)&sender);
    return n == sizeof(struct aether_router_result) && sender == service &&
           reply[0] == AETHER_ROUTER_RESULT ? 0 : -1;
}

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service) || !service) return fail(1);
    uint8_t result[sizeof(struct aether_router_result)];
    if (query(service, AETHER_ROUTER_KIND_ADDRESS, result) || result[1] != AETHER_ROUTER_EMPTY) return fail(2);
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    uint64_t last_query = started;
    for (;;) {
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (now - last_query >= 100 || now == started) {
            last_query = now;
            if (query(service, AETHER_ROUTER_KIND_DNS, result)) return fail(3);
            if (result[1] == AETHER_ROUTER_OK) break;
            if (result[1] != AETHER_ROUTER_EMPTY) return fail(3);
        }
        if (now - started >= 2000) return fail(3);
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (result[4] != 0x20 || result[5] != 1 || result[6] != 0x48 || result[19] != 0x53) return fail(3);
    if (query(service, AETHER_ROUTER_KIND_SEARCH, result) || result[1] != AETHER_ROUTER_OK || result[3] != 8) return fail(4);
    uint32_t generation = (uint32_t)result[4] << 24 | (uint32_t)result[5] << 16 |
                          (uint32_t)result[6] << 8 | result[7];
    uint8_t request[8] = {AETHER_SEARCH_READ, 0, 0, 0,
                          (uint8_t)(generation >> 24), (uint8_t)(generation >> 16),
                          (uint8_t)(generation >> 8), (uint8_t)generation};
    uint8_t response[64];
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request)) != sizeof(request)) return fail(5);
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
                             (uintptr_t)response, sizeof(response), (uintptr_t)&sender);
    static const char expected[] = "lan.test";
    if (sender != service || n != 4 + sizeof(expected) - 1 || response[0] != AETHER_SEARCH_READ_RESULT ||
        response[1] != AETHER_ROUTER_OK || response[2] || response[3]) return fail(6);
    for (unsigned i = 0; i < sizeof(expected) - 1; ++i)
        if (response[4 + i] != (uint8_t)expected[i]) return fail(7);
    static const char passed[] = "AETHER DHCP INFO PASS\n";
    aether_write(passed, sizeof(passed) - 1);
    return 0;
}
