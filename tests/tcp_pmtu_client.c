#include "include/aether.h"
#include "include/router_protocol.h"
#include "include/tcp_protocol.h"
#include "tcp_stream.h"

static uint64_t service;
static uint8_t request[64], reply[64];

static void put16(uint8_t *p, unsigned value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static int exchange(size_t size, uint8_t operation) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, size) != (int64_t)size)
        return -1;
    int64_t received = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)reply, sizeof(reply), (uintptr_t)&sender);
    return sender == service && received >= 2 && reply[0] == operation ? (int)received : -1;
}

static bool tcp_ok(size_t size, uint8_t operation) {
    return exchange(size, operation) == 2 && reply[1] == AETHER_TCP_OK;
}

int aether_main(void) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    struct aether_route_query route = {.operation = AETHER_ROUTE_QUERY,
        .destination = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1}};
    struct aether_route_result result;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&route, sizeof(route)) != sizeof(route) ||
            aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result, sizeof(result),
                         (uintptr_t)&sender) != sizeof(result) || sender != service ||
            result.operation != AETHER_ROUTE_RESULT) return 1;
        if (result.status == AETHER_ROUTE_STATUS_OK) break;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 500);
    if (result.status != AETHER_ROUTE_STATUS_OK) return 1;

    request[0] = AETHER_TCP_OPEN;
    put16(request + 1, 40300);
    for (unsigned i = 0; i < 16; ++i) request[3 + i] = route.destination[i];
    put16(request + 19, 8080);
    if (!tcp_ok(21, AETHER_TCP_OPEN_RESULT)) return 1;
    bool connected = false;
    start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        request[0] = AETHER_TCP_STATUS;
        if (exchange(1, AETHER_TCP_STATUS_RESULT) != 7 || reply[1] != AETHER_TCP_OK) return 1;
        if (reply[2] == AETHER_TCP_ESTABLISHED) { connected = true; break; }
        if (reply[2] == AETHER_TCP_FAILED) return 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 1000);
    if (!connected) return 1;

    for (unsigned offset = 0; offset < 1500;) {
        unsigned count = 1500 - offset;
        if (count > 63) count = 63;
        request[0] = AETHER_TCP_WRITE;
        for (unsigned i = 0; i < count; ++i) request[i + 1] = (uint8_t)((offset + i) % 251);
        if (exchange(count + 1, AETHER_TCP_WRITE_RESULT) != 4 || reply[1] != AETHER_TCP_OK ||
            reply[2] || reply[3] != count) return 1;
        offset += count;
    }

    static const char queued[] = "AETHER TCP PMTU QUEUED\n";
    aether_write(queued, sizeof(queued) - 1);

    start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        request[0] = AETHER_TCP_STATUS;
        if (exchange(1, AETHER_TCP_STATUS_RESULT) != 7 || reply[1] != AETHER_TCP_OK ||
            reply[2] == AETHER_TCP_FAILED) return 1;
        if ((((unsigned)reply[5] << 8) | reply[6]) == AETHER_TCP_TX_CAPACITY) {
            static const char passed[] = "AETHER TCP PMTU CLIENT PASS\n";
            aether_write(passed, sizeof(passed) - 1);
            return 0;
        }
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 1000);
    return 1;
}
