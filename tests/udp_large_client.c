#include "include/aether.h"
#include "include/udp_protocol.h"
#include "include/router_protocol.h"

static uint64_t service;
static uint8_t message[64], reply[64];

static int exchange(size_t size, uint8_t operation, uint8_t status) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)message, size) != (int64_t)size) return -1;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)reply,
                            sizeof(reply), (uintptr_t)&sender);
    if (sender != service || n < 2 || reply[0] != operation || reply[1] != status) return -1;
    return (int)n;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint8_t pattern(unsigned n) { return (uint8_t)(n % 251u); }

int aether_main(void) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    message[0] = AETHER_UDP_BIND_QUEUED;
    put16(message + 1, 40000);
    if (exchange(3, AETHER_UDP_BIND_QUEUED_RESULT, AETHER_UDP_OK) != 2) return 1;
    message[0] = AETHER_UDP_RECV;
    if (exchange(1, AETHER_UDP_RECV_RESULT, AETHER_UDP_EMPTY) != 2) return 1;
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
    for (unsigned i = 0; i < 16; ++i) message[1 + i] = route.destination[i];
    message[0] = AETHER_UDP_BEGIN;
    put16(message + 17, 9000);
    put16(message + 19, AETHER_UDP_QUEUED_MAX + 1);
    if (exchange(21, AETHER_UDP_BEGIN_RESULT, AETHER_UDP_TOO_LARGE) != 2) return 1;
    put16(message + 19, AETHER_UDP_QUEUED_MAX);
    if (exchange(21, AETHER_UDP_BEGIN_RESULT, AETHER_UDP_OK) != 2 ||
        exchange(21, AETHER_UDP_BEGIN_RESULT, AETHER_UDP_BUSY) != 2) return 1;
    message[0] = AETHER_UDP_CANCEL;
    if (exchange(1, AETHER_UDP_CANCEL_RESULT, AETHER_UDP_OK) != 2 ||
        exchange(1, AETHER_UDP_CANCEL_RESULT, AETHER_UDP_EMPTY) != 2) return 1;
    message[0] = AETHER_UDP_BEGIN;
    for (unsigned i = 0; i < 16; ++i) message[1 + i] = route.destination[i];
    put16(message + 17, 9000);
    put16(message + 19, AETHER_UDP_QUEUED_MAX);
    if (exchange(21, AETHER_UDP_BEGIN_RESULT, AETHER_UDP_OK) != 2) return 1;
    message[0] = AETHER_UDP_COMMIT;
    if (exchange(1, AETHER_UDP_COMMIT_RESULT, AETHER_UDP_INCOMPLETE) != 2) return 1;
    message[0] = AETHER_UDP_CHUNK;
    put16(message + 1, 1);
    message[3] = 0;
    if (exchange(4, AETHER_UDP_CHUNK_RESULT, AETHER_UDP_OFFSET) != 2) return 1;
    for (unsigned offset = 0; offset < AETHER_UDP_QUEUED_MAX;) {
        unsigned count = AETHER_UDP_QUEUED_MAX - offset;
        if (count > AETHER_UDP_CHUNK_MAX) count = AETHER_UDP_CHUNK_MAX;
        put16(message + 1, offset);
        for (unsigned i = 0; i < count; ++i) message[3 + i] = pattern(offset + i);
        if (exchange(3 + count, AETHER_UDP_CHUNK_RESULT, AETHER_UDP_OK) != 2) return 1;
        offset += count;
    }
    message[0] = AETHER_UDP_COMMIT;
    if (exchange(1, AETHER_UDP_COMMIT_RESULT, AETHER_UDP_OK) != 2) return 1;
    aether_write("AETHER UDP LARGE SEND PASS\n", 27);
    start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        message[0] = AETHER_UDP_RECV;
        int n = exchange(1, AETHER_UDP_RECV_RESULT, AETHER_UDP_OK);
        if (n == 24) break;
        if (n != -1 || (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start >= 1000) return 1;
        if (reply[0] != AETHER_UDP_RECV_RESULT || reply[1] != AETHER_UDP_EMPTY) return 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (reply[2] != 0x20 || reply[7] != 1 || reply[17] != 1 ||
        get16(reply + 18) != 9000 || get16(reply + 20) != 40000 ||
        get16(reply + 22) != AETHER_UDP_QUEUED_MAX) return 1;
    message[0] = AETHER_UDP_READ;
    put16(message + 1, AETHER_UDP_QUEUED_MAX + 1);
    if (exchange(3, AETHER_UDP_READ_RESULT, AETHER_UDP_OFFSET) != 2) return 1;
    for (unsigned offset = 0; offset < AETHER_UDP_QUEUED_MAX;) {
        unsigned count = AETHER_UDP_QUEUED_MAX - offset;
        if (count > AETHER_UDP_READ_MAX) count = AETHER_UDP_READ_MAX;
        put16(message + 1, offset);
        if (exchange(3, AETHER_UDP_READ_RESULT, AETHER_UDP_OK) != (int)(4 + count) ||
            get16(reply + 2) != offset) return 1;
        for (unsigned i = 0; i < count; ++i)
            if (reply[4 + i] != pattern(offset + i)) return 1;
        offset += count;
    }
    message[0] = AETHER_UDP_RELEASE;
    if (exchange(1, AETHER_UDP_RELEASE_RESULT, AETHER_UDP_OK) != 2 ||
        exchange(1, AETHER_UDP_RELEASE_RESULT, AETHER_UDP_EMPTY) != 2) return 1;
    message[0] = AETHER_UDP_CLOSE;
    if (exchange(1, AETHER_UDP_CLOSE_RESULT, AETHER_UDP_OK) != 2) return 1;
    aether_write("AETHER UDP LARGE CLIENT PASS\n", 29);
    return 0;
}
