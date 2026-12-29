#include "dns.h"
#include "include/aether.h"
#include "include/tcp_protocol.h"
#include "tcp_stream.h"

struct tcp_dns {
    uint64_t service;
    uint8_t message[64], reply[64];
    uint8_t pending[62];
    size_t pending_start, pending_length;
    bool urgent_pending;
    uint16_t urgent_offset;
};
/* AEX tasks have one execution thread. This workspace is shared by calls
   within the task and makes the TCP resolver non-reentrant. */
static uint8_t response[AETHER_DNS_MAX_TCP_MESSAGE];
static int exchange(struct tcp_dns *t, size_t length, uint8_t operation) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, t->service, (uintptr_t)t->message, length) != (int64_t)length)
        return -1;
    for (;;) {
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)t->reply,
                                sizeof(t->reply), (uintptr_t)&sender);
        if (sender != t->service || n < 2) return -1;
        if (n == 4 && t->reply[0] == AETHER_TCP_URGENT_EVENT) {
            t->urgent_pending = t->reply[1] != 0;
            t->urgent_offset = (uint16_t)((uint16_t)t->reply[2] << 8 | t->reply[3]);
            continue;
        }
        return t->reply[0] == operation ? (int)n : -1;
    }
}
static bool command(struct tcp_dns *t, uint8_t op, uint8_t result) {
    t->message[0] = op;
    return exchange(t, 1, result) == 2 && t->reply[1] == AETHER_TCP_OK;
}
static bool elapsed(uint64_t start, uint64_t timeout) {
    return (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start >= timeout;
}
static void yield(void) { (void)aether_call0(AETHER_SYS_YIELD); }
static void finish(struct tcp_dns *t, bool graceful) {
    if (graceful && command(t, AETHER_TCP_CLOSE, AETHER_TCP_CLOSE_RESULT) &&
        command(t, AETHER_TCP_RELEASE, AETHER_TCP_RELEASE_RESULT)) return;
    (void)command(t, AETHER_TCP_ABORT, AETHER_TCP_ABORT_RESULT);
}
static enum aether_dns_status read_exact(struct tcp_dns *t, uint8_t *out, size_t length,
                                         uint64_t start, uint64_t timeout) {
    size_t offset = 0;
    while (offset < length) {
        if (elapsed(start, timeout)) return AETHER_DNS_TIMEOUT;
        if (t->pending_start < t->pending_length) {
            out[offset++] = t->pending[t->pending_start++];
            continue;
        }
        t->message[0] = AETHER_TCP_READ;
        int n = exchange(t, 1, AETHER_TCP_READ_RESULT);
        if (n == 2 && t->reply[1] == AETHER_TCP_EMPTY) { yield(); continue; }
        if (n < 3 || t->reply[1] != AETHER_TCP_OK)
            return AETHER_DNS_TRANSPORT;
        t->pending_start = 0; t->pending_length = (size_t)(n - 2);
        for (int i = 2; i < n; ++i) t->pending[i - 2] = t->reply[i];
    }
    return AETHER_DNS_OK;
}
static enum aether_dns_status resolve_tcp(uint64_t service, const uint8_t server[16],
    uint16_t port, uint16_t id, const char *name, uint64_t timeout,
    struct aether_dns_answers *answers) {
    uint8_t packet[273];
    size_t length = aether_dns_query_aaaa(name, id, packet + 2, sizeof(packet) - 2);
    if (!length) return AETHER_DNS_INVALID;
    /* EDNS advertises a UDP datagram size. TCP does not need the OPT record;
       omit it here so fallback is independent of UDP EDNS negotiation. */
    length -= 11;
    packet[12] = packet[13] = 0; /* ARCOUNT. */
    packet[0] = (uint8_t)(length >> 8); packet[1] = (uint8_t)length;
    length += 2;
    struct tcp_dns t = {.service = service};
    t.message[0] = AETHER_TCP_OPEN;
    t.message[1] = (uint8_t)(port >> 8); t.message[2] = (uint8_t)port;
    for (unsigned i = 0; i < 16; ++i) t.message[3 + i] = server[i];
    t.message[19] = 0; t.message[20] = 53;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    int n = exchange(&t, 21, AETHER_TCP_OPEN_RESULT);
    if (n != 2) return AETHER_DNS_TRANSPORT;
    if (t.reply[1] == AETHER_TCP_BUSY) return AETHER_DNS_BUSY;
    if (t.reply[1] == AETHER_TCP_NO_ENTROPY) return AETHER_DNS_NO_ENTROPY;
    if (t.reply[1] != AETHER_TCP_OK) return AETHER_DNS_TRANSPORT;
    enum aether_dns_status status = AETHER_DNS_TRANSPORT;
    for (;;) {
        if (elapsed(start, timeout)) { status = AETHER_DNS_TIMEOUT; goto done; }
        t.message[0] = AETHER_TCP_STATUS;
        n = exchange(&t, 1, AETHER_TCP_STATUS_RESULT);
        if (n != 7 || t.reply[1] != AETHER_TCP_OK) goto done;
        if (t.reply[2] == AETHER_TCP_ESTABLISHED) break;
        if (t.reply[2] == AETHER_TCP_FAILED || t.reply[2] == AETHER_TCP_CLOSED) goto done;
        yield();
    }
    for (size_t offset = 0; offset < length;) {
        if (elapsed(start, timeout)) { status = AETHER_DNS_TIMEOUT; goto done; }
        size_t count = length - offset;
        if (count > 63) count = 63;
        t.message[0] = AETHER_TCP_WRITE;
        for (size_t i = 0; i < count; ++i) t.message[1 + i] = packet[offset + i];
        n = exchange(&t, count + 1, AETHER_TCP_WRITE_RESULT);
        if (n != 4) goto done;
        if (t.reply[1] == AETHER_TCP_BUSY) { yield(); continue; }
        if (t.reply[1] != AETHER_TCP_OK || t.reply[2] || t.reply[3] != count) goto done;
        offset += count;
    }
    status = read_exact(&t, packet, 2, start, timeout);
    if (status != AETHER_DNS_OK) goto done;
    length = (size_t)packet[0] << 8 | packet[1];
    if (length < 12) { status = AETHER_DNS_INVALID; goto done; }
    status = read_exact(&t, response, length, start, timeout);
    if (status == AETHER_DNS_OK) status = aether_dns_parse_aaaa(response, length, name, id, answers);
done:
    finish(&t, status != AETHER_DNS_TIMEOUT && status != AETHER_DNS_TRANSPORT);
    return status;
}
enum aether_dns_status aether_dns_resolve_aaaa_with_tcp(uint64_t service, const uint8_t server[16],
    uint16_t port, uint16_t id, const char *name, uint64_t timeout,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    enum aether_dns_status status = aether_dns_resolve_aaaa(service, server, port, id, name,
                                                            timeout, answers, stats);
    if (status != AETHER_DNS_TRUNCATED) return status;
    return resolve_tcp(service, server, port, id, name, timeout, answers);
}
