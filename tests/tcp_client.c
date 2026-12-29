#include "include/aether.h"
#include "include/router_protocol.h"
#include "include/tcp_protocol.h"
#include "tcp_stream.h"

static uint64_t service;
static uint8_t message[64], reply[64];
static bool urgent_event_seen;
static uint16_t urgent_event_offset;
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static int exchange(size_t size, uint8_t op) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)message, size) != (int64_t)size) return -1;
    for (;;) {
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)reply, sizeof(reply),
                                (uintptr_t)&sender);
        if (sender != service || n < 2) return -1;
        if (n == 4 && reply[0] == AETHER_TCP_URGENT_EVENT) {
            urgent_event_seen = reply[1] != 0;
            urgent_event_offset = (uint16_t)((uint16_t)reply[2] << 8 | reply[3]);
            continue;
        }
        return reply[0] == op ? (int)n : -1;
    }
}
static bool ok(size_t size, uint8_t op) { return exchange(size, op) == 2 && reply[1] == AETHER_TCP_OK; }
static bool wait_state(enum aether_tcp_state state) {
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        message[0] = AETHER_TCP_STATUS;
        if (exchange(1, AETHER_TCP_STATUS_RESULT) != 7 || reply[1] != AETHER_TCP_OK) return false;
        if (reply[2] == state) return true;
        if (reply[2] == AETHER_TCP_FAILED) return false;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 1000);
    return false;
}
static bool write_text(const char *text, unsigned n) {
    message[0] = AETHER_TCP_WRITE;
    for (unsigned i = 0; i < n; ++i) message[1 + i] = (uint8_t)text[i];
    return exchange(n + 1, AETHER_TCP_WRITE_RESULT) == 4 && reply[1] == AETHER_TCP_OK &&
           reply[2] == 0 && reply[3] == n;
}
static bool write_urgent_text(const char *text, unsigned n) {
    message[0] = AETHER_TCP_WRITE_URGENT;
    for (unsigned i = 0; i < n; ++i) message[1 + i] = (uint8_t)text[i];
    return exchange(n + 1, AETHER_TCP_WRITE_URGENT_RESULT) == 4 && reply[1] == AETHER_TCP_OK &&
           reply[2] == 0 && reply[3] == n;
}
static bool read_text(const char *text, unsigned length) {
    unsigned used = 0;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        message[0] = AETHER_TCP_READ;
        int n = exchange(1, AETHER_TCP_READ_RESULT);
        if (n < 2) return false;
        if (reply[1] == AETHER_TCP_EMPTY) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (reply[1] != AETHER_TCP_OK || (unsigned)(n - 2) > length - used) return false;
        for (int i = 2; i < n; ++i) if (reply[i] != (uint8_t)text[used++]) return false;
        if (used == length) return true;
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 1000);
    return false;
}
static bool urgent_offset(bool pending, unsigned expected) {
    message[0] = AETHER_TCP_URGENT;
    int n = exchange(1, AETHER_TCP_URGENT_RESULT);
    return n == 5 && reply[1] == AETHER_TCP_OK && reply[2] == (pending ? 1 : 0) &&
           (((unsigned)reply[3] << 8) | reply[4]) == expected;
}
static bool wait_urgent_clear(void) {
    if (!urgent_event_seen && urgent_event_offset == 0) return true;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        uint64_t sender = 0;
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)reply, sizeof(reply),
                                (uintptr_t)&sender);
        if (n == 4 && sender == service && reply[0] == AETHER_TCP_URGENT_EVENT) {
            urgent_event_seen = reply[1] != 0;
            urgent_event_offset = (uint16_t)((uint16_t)reply[2] << 8 | reply[3]);
            if (!urgent_event_seen) return urgent_event_offset == 0;
        } else if (n != -AETHER_EAGAIN) return false;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 1000);
    return false;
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
    message[0] = AETHER_TCP_OPEN; put16(message + 1, 40000);
    for (unsigned i = 0; i < 16; ++i) message[3 + i] = route.destination[i];
    put16(message + 19, 8080);
    if (!ok(21, AETHER_TCP_OPEN_RESULT)) {
        aether_write("AETHER TCP CONNECT REQUEST FAILED\n", sizeof("AETHER TCP CONNECT REQUEST FAILED\n") - 1);
        return 1;
    }
    if (!wait_state(AETHER_TCP_ESTABLISHED)) {
        aether_write("AETHER TCP ESTABLISH FAILED\n", sizeof("AETHER TCP ESTABLISH FAILED\n") - 1);
        return 1;
    }
    if (!write_text("hello", 5)) {
        aether_write("AETHER TCP WRITE FAILED ", sizeof("AETHER TCP WRITE FAILED ") - 1);
        if (reply[0] == AETHER_TCP_WRITE_RESULT && reply[1] == AETHER_TCP_NO_STREAM)
            aether_write("NO TCP STREAM\n", sizeof("NO TCP STREAM\n") - 1);
        else if (reply[0] == AETHER_TCP_WRITE_RESULT && reply[1] == AETHER_TCP_BUSY)
            aether_write("STREAM BUSY\n", sizeof("STREAM BUSY\n") - 1);
        else if (reply[0] == AETHER_TCP_WRITE_RESULT && reply[1] == AETHER_TCP_INVALID)
            aether_write("WRITE REQUEST INVALID\n", sizeof("WRITE REQUEST INVALID\n") - 1);
        else aether_write("INVALID REPLY\n", sizeof("INVALID REPLY\n") - 1);
        return 1;
    }
    uint64_t urgent_start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        if (urgent_offset(true, 3)) break;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - urgent_start < 1000);
    if (!urgent_offset(true, 3) || !urgent_event_seen || urgent_event_offset != 3 ||
        !read_text("world", 5) || !wait_urgent_clear() ||
        !urgent_offset(false, 0)) return 1;
    message[0] = AETHER_TCP_CLOSE;
    if (!ok(1, AETHER_TCP_CLOSE_RESULT) || !wait_state(AETHER_TCP_TIME_WAIT)) return 1;
    message[0] = AETHER_TCP_RELEASE;
    if (!ok(1, AETHER_TCP_RELEASE_RESULT)) return 1;
    message[0] = AETHER_TCP_LISTEN_REQUEST; put16(message + 1, 40001);
    if (!ok(3, AETHER_TCP_LISTEN_RESULT)) return 1;
    aether_write("AETHER TCP LISTEN READY\n", 24);
    if (!wait_state(AETHER_TCP_ESTABLISHED) || !read_text("ping", 4) ||
        !write_urgent_text("pong", 4)) return 1;
    message[0] = AETHER_TCP_CLOSE;
    if (!ok(1, AETHER_TCP_CLOSE_RESULT) || !wait_state(AETHER_TCP_TIME_WAIT)) return 1;
    message[0] = AETHER_TCP_RELEASE;
    if (!ok(1, AETHER_TCP_RELEASE_RESULT)) return 1;
    /* More active closes than there are full stream slots exercise TIME-WAIT
       retention while new connections continue to open. */
    for (unsigned i = 0; i < 6; ++i) {
        message[0] = AETHER_TCP_OPEN; put16(message + 1, 40100 + i);
        for (unsigned j = 0; j < 16; ++j) message[3 + j] = route.destination[j];
        put16(message + 19, 8080);
        if (!ok(21, AETHER_TCP_OPEN_RESULT) || !wait_state(AETHER_TCP_ESTABLISHED)) return 1;
        message[0] = AETHER_TCP_CLOSE;
        if (!ok(1, AETHER_TCP_CLOSE_RESULT) || !wait_state(AETHER_TCP_TIME_WAIT)) return 1;
        message[0] = AETHER_TCP_RELEASE;
        if (!ok(1, AETHER_TCP_RELEASE_RESULT)) return 1;
        message[0] = AETHER_TCP_OPEN; put16(message + 1, 40100 + i);
        if (exchange(21, AETHER_TCP_OPEN_RESULT) != 2 || reply[1] != AETHER_TCP_BUSY) return 1;
    }
    message[0] = AETHER_TCP_OPEN; put16(message + 1, 40200);
    for (unsigned i = 0; i < 16; ++i) message[3 + i] = route.destination[i];
    put16(message + 19, 8080);
    if (!ok(21, AETHER_TCP_OPEN_RESULT) || !wait_state(AETHER_TCP_ESTABLISHED)) return 1;
    for (unsigned offset = 0; offset < 1500;) {
        unsigned count = 1500 - offset;
        if (count > 63) count = 63;
        message[0] = AETHER_TCP_WRITE;
        for (unsigned i = 0; i < count; ++i) message[i + 1] = (uint8_t)((offset + i) % 251);
        if (exchange(count + 1, AETHER_TCP_WRITE_RESULT) != 4 || reply[1] != AETHER_TCP_OK ||
            reply[2] || reply[3] != count) return 1;
        offset += count;
    }
    message[0] = AETHER_TCP_CLOSE;
    if (!ok(1, AETHER_TCP_CLOSE_RESULT) || !wait_state(AETHER_TCP_TIME_WAIT)) return 1;
    message[0] = AETHER_TCP_RELEASE;
    if (!ok(1, AETHER_TCP_RELEASE_RESULT)) return 1;
    aether_write("AETHER TCP TIMEWAIT READY\n", 26);
    uint64_t linger_start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - linger_start < 100)
        (void)aether_call0(AETHER_SYS_YIELD);
    aether_write("AETHER TCP CLIENT PASS\n", 23);
    return 0;
}
