#ifndef AETHER_HTTP_TRANSPORT_H
#define AETHER_HTTP_TRANSPORT_H
#include "http.h"
#include "include/aether.h"
#include "include/tcp_protocol.h"
#include "tcp_stream.h"

struct http_transport {
    uint64_t service, start, timeout;
    uint8_t message[64], reply[64];
    bool pending, opened, urgent_pending;
    uint16_t urgent_offset;
};
static inline uint64_t clock_ticks(void) { return (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS); }
static inline bool expired(const struct http_transport *t) { return clock_ticks() - t->start >= t->timeout; }
static inline void yield(void) { (void)aether_call0(AETHER_SYS_YIELD); }
static inline int receive_reply(struct http_transport *t, uint8_t operation) {
    while (!expired(t)) {
        uint64_t sender = 0;
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM, (uintptr_t)t->reply,
                                sizeof(t->reply), (uintptr_t)&sender);
        if (n >= 0) {
            if (sender != t->service) return -1;
            if (n == 4 && t->reply[0] == AETHER_TCP_URGENT_EVENT) {
                t->urgent_pending = t->reply[1] != 0;
                t->urgent_offset = (uint16_t)((uint16_t)t->reply[2] << 8 | t->reply[3]);
                continue;
            }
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
static inline int exchange(struct http_transport *t, size_t size, uint8_t operation) {
    if (t->pending) return -1;
    while (!expired(t)) {
        int64_t n = aether_call3(AETHER_SYS_IPC_SEND, t->service, (uintptr_t)t->message, size);
        if (n == (int64_t)size) { t->pending = true; break; }
        if (n != -AETHER_EAGAIN) return -1;
        yield();
    }
    return t->pending ? receive_reply(t, operation) : -1;
}
static inline bool command(struct http_transport *t, uint8_t op, uint8_t reply) {
    t->message[0] = op;
    return exchange(t, 1, reply) == 2 && t->reply[1] == AETHER_TCP_OK;
}
static inline void finish(struct http_transport *t, bool success) {
    /* Cleanup has its own short deadline, including after the request timed out. */
    t->start = clock_ticks(); t->timeout = AETHER_CLOCK_HZ;
    if (t->pending && receive_reply(t, 0) < 0) return;
    if (success && command(t, AETHER_TCP_CLOSE, AETHER_TCP_CLOSE_RESULT) &&
        command(t, AETHER_TCP_RELEASE, AETHER_TCP_RELEASE_RESULT)) return;
    (void)command(t, AETHER_TCP_ABORT, AETHER_TCP_ABORT_RESULT);
}
static inline enum aether_http_result failure(const struct http_transport *t) {
    return expired(t) ? AETHER_HTTP_TIMEOUT : AETHER_HTTP_TRANSPORT;
}

static inline enum aether_http_result open_transport(struct http_transport *t,
    const uint8_t address[16], uint16_t local_port, uint16_t remote_port) {
    int n;
    for (;;) {
        t->message[0] = AETHER_TCP_OPEN;
        t->message[1] = (uint8_t)(local_port >> 8); t->message[2] = (uint8_t)local_port;
        for (unsigned i = 0; i < 16; ++i) t->message[3 + i] = address[i];
        t->message[19] = (uint8_t)(remote_port >> 8); t->message[20] = (uint8_t)remote_port;
        n = exchange(t, 21, AETHER_TCP_OPEN_RESULT);
        if (n != 2) return failure(t);
        if (t->reply[1] != AETHER_TCP_BUSY) break;
        if (expired(t)) return AETHER_HTTP_BUSY;
        yield();
    }
    if (t->reply[1] == AETHER_TCP_NO_ENTROPY) return AETHER_HTTP_NO_ENTROPY;
    if (t->reply[1] != AETHER_TCP_OK) return AETHER_HTTP_TRANSPORT;
    t->opened=true;
    for (;;) {
        t->message[0] = AETHER_TCP_STATUS;
        n = exchange(t, 1, AETHER_TCP_STATUS_RESULT);
        if (n != 7 || t->reply[1] != AETHER_TCP_OK) return failure(t);
        if (t->reply[2] == AETHER_TCP_ESTABLISHED) return AETHER_HTTP_OK;
        if (t->reply[2] == AETHER_TCP_FAILED || t->reply[2] == AETHER_TCP_CLOSED)
            return AETHER_HTTP_TRANSPORT;
        yield();
    }
}
static inline bool write_transport(struct http_transport *t, const uint8_t *data, size_t length) {
    for (size_t at=0; at<length;) {
        size_t count=length-at;
        if (count>63) count=63;
        t->message[0]=AETHER_TCP_WRITE;
        for (size_t i=0; i<count; ++i) t->message[i+1]=data[at+i];
        int n=exchange(t,count+1,AETHER_TCP_WRITE_RESULT);
        if (n==4 && t->reply[1]==AETHER_TCP_BUSY && !t->reply[2] && !t->reply[3]) {
            yield(); continue;
        }
        if (n!=4 || t->reply[1]!=AETHER_TCP_OK) return false;
        size_t accepted=(size_t)t->reply[2]<<8|t->reply[3];
        if (!accepted || accepted>count) return false;
        at+=accepted;
    }
    return true;
}
/* Returns 1 for data, 0 for TCP EOF and -1 for failure. */
static inline int read_transport(struct http_transport *t, uint8_t *data, size_t capacity,
                                  size_t *length) {
    for (;;) {
        t->message[0]=AETHER_TCP_READ;
        int n=exchange(t,1,AETHER_TCP_READ_RESULT);
        if (n==2 && t->reply[1]==AETHER_TCP_EMPTY) { yield(); continue; }
        if (n==2 && t->reply[1]==AETHER_TCP_EOF) { *length=0; return 0; }
        if (n<3 || t->reply[1]!=AETHER_TCP_OK || (size_t)(n-2)>capacity) return -1;
        *length=(size_t)n-2;
        for (size_t i=0; i<*length; ++i) data[i]=t->reply[i+2];
        return 1;
    }
}
#endif
