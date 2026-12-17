#include "http.h"
#include "include/aether.h"
#include "include/tcp_protocol.h"
#include "tcp_stream.h"

struct http_transport {
    uint64_t service, start, timeout;
    uint8_t message[64], reply[64];
    bool pending;
};
static uint64_t clock_ticks(void) { return (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS); }
static bool expired(const struct http_transport *t) { return clock_ticks() - t->start >= t->timeout; }
static void yield(void) { (void)aether_call0(AETHER_SYS_YIELD); }
static int receive_reply(struct http_transport *t, uint8_t operation) {
    while (!expired(t)) {
        uint64_t sender = 0;
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)t->reply,
                                sizeof(t->reply), (uintptr_t)&sender);
        if (n >= 0) {
            if (sender != t->service) return -1;
            t->pending = false;
            return n >= 2 && (!operation || t->reply[0] == operation) ? (int)n : -1;
        }
        if (n != -AETHER_EAGAIN || aether_call1(AETHER_SYS_IPC_PEER_ALIVE, t->service) != 1) return -1;
        yield();
    }
    return -1;
}
/* Only one request is in flight. Polling keeps the deadline effective even
   if the service exits before replying. */
static int exchange(struct http_transport *t, size_t size, uint8_t operation) {
    if (t->pending) return -1;
    while (!expired(t)) {
        int64_t n = aether_call3(AETHER_SYS_IPC_SEND, t->service, (uintptr_t)t->message, size);
        if (n == (int64_t)size) { t->pending = true; break; }
        if (n != -AETHER_EAGAIN) return -1;
        yield();
    }
    return t->pending ? receive_reply(t, operation) : -1;
}
static bool command(struct http_transport *t, uint8_t op, uint8_t reply) {
    t->message[0] = op;
    return exchange(t, 1, reply) == 2 && t->reply[1] == AETHER_TCP_OK;
}
static void finish(struct http_transport *t, bool success) {
    /* Cleanup has its own short deadline, including after the request timed out. */
    t->start = clock_ticks(); t->timeout = AETHER_CLOCK_HZ;
    if (t->pending && receive_reply(t, 0) < 0) return;
    if (success && command(t, AETHER_TCP_CLOSE, AETHER_TCP_CLOSE_RESULT) &&
        command(t, AETHER_TCP_RELEASE, AETHER_TCP_RELEASE_RESULT)) return;
    (void)command(t, AETHER_TCP_ABORT, AETHER_TCP_ABORT_RESULT);
}
static enum aether_http_result failure(const struct http_transport *t) {
    return expired(t) ? AETHER_HTTP_TIMEOUT : AETHER_HTTP_TRANSPORT;
}
enum aether_http_result aether_http_get_ipv6(uint64_t service, const uint8_t address[16],
    uint16_t local_port, uint16_t remote_port, const char *authority, const char *target,
    uint64_t timeout, uint8_t *body, size_t capacity, struct aether_http_response *response) {
    uint8_t request[AETHER_HTTP_REQUEST_MAX];
    if (!service || !address || !local_port || !remote_port || !timeout || !response ||
        (!body && capacity)) return AETHER_HTTP_BAD_ARGUMENT;
    *response = (struct aether_http_response){0};
    size_t length = aether_http_get_request(authority, target, request, sizeof(request));
    if (!length) return AETHER_HTTP_BAD_ARGUMENT;
    struct http_transport t = {.service = service, .start = clock_ticks(), .timeout = timeout};
    int n;
    for (;;) {
        t.message[0] = AETHER_TCP_OPEN;
        t.message[1] = (uint8_t)(local_port >> 8); t.message[2] = (uint8_t)local_port;
        for (unsigned i = 0; i < 16; ++i) t.message[3 + i] = address[i];
        t.message[19] = (uint8_t)(remote_port >> 8); t.message[20] = (uint8_t)remote_port;
        n = exchange(&t, 21, AETHER_TCP_OPEN_RESULT);
        if (n != 2) {
            enum aether_http_result error = failure(&t);
            if (t.pending) finish(&t, false);
            return error;
        }
        if (t.reply[1] != AETHER_TCP_BUSY) break;
        if (expired(&t)) return AETHER_HTTP_BUSY;
        yield();
    }
    if (t.reply[1] == AETHER_TCP_NO_ENTROPY) return AETHER_HTTP_NO_ENTROPY;
    if (t.reply[1] != AETHER_TCP_OK) return AETHER_HTTP_TRANSPORT;
    enum aether_http_result status = AETHER_HTTP_TRANSPORT;
    for (;;) {
        t.message[0] = AETHER_TCP_STATUS;
        n = exchange(&t, 1, AETHER_TCP_STATUS_RESULT);
        if (n != 7 || t.reply[1] != AETHER_TCP_OK) { status = failure(&t); goto done; }
        if (t.reply[2] == AETHER_TCP_ESTABLISHED) break;
        if (t.reply[2] == AETHER_TCP_FAILED || t.reply[2] == AETHER_TCP_CLOSED) goto done;
        yield();
    }
    for (size_t at = 0; at < length;) {
        size_t count = length - at;
        if (count > 63) count = 63;
        t.message[0] = AETHER_TCP_WRITE;
        for (size_t i = 0; i < count; ++i) t.message[i + 1] = request[at + i];
        n = exchange(&t, count + 1, AETHER_TCP_WRITE_RESULT);
        if (n == 2 && t.reply[1] == AETHER_TCP_BUSY) { yield(); continue; }
        if (n != 4 || t.reply[1] != AETHER_TCP_OK || t.reply[2] || t.reply[3] != count) {
            status = failure(&t); goto done;
        }
        at += count;
    }
    struct aether_http_parser parser;
    aether_http_parser_init(&parser, body, capacity);
    for (;;) {
        t.message[0] = AETHER_TCP_READ;
        n = exchange(&t, 1, AETHER_TCP_READ_RESULT);
        if (n == 2 && t.reply[1] == AETHER_TCP_EMPTY) { yield(); continue; }
        enum aether_http_parse_result parsed;
        if (n == 2 && t.reply[1] == AETHER_TCP_EOF) parsed = aether_http_eof(&parser);
        else if (n >= 3 && t.reply[1] == AETHER_TCP_OK)
            parsed = aether_http_feed(&parser, t.reply + 2, (size_t)n - 2, 0);
        else { status = failure(&t); goto done; }
        if (parsed == AETHER_HTTP_MORE) continue;
        if (parsed == AETHER_HTTP_LIMIT) status = AETHER_HTTP_TOO_LARGE;
        else if (parsed == AETHER_HTTP_INVALID) status = AETHER_HTTP_BAD_RESPONSE;
        else {
            response->status = parser.status; response->length = parser.length;
            status = AETHER_HTTP_OK;
        }
        break;
    }
done:
    finish(&t, status == AETHER_HTTP_OK);
    return status;
}
