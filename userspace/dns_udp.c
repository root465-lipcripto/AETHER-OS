#include "dns.h"
#include "include/aether.h"
#include "include/udp_protocol.h"
#include "include/router_protocol.h"

struct dns_transport {
    uint64_t service;
    uint8_t message[64], reply[64];
};
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static int exchange(struct dns_transport *t, size_t size, uint8_t op) {
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, t->service, (uintptr_t)t->message, size) != (int64_t)size) return -1;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)t->reply,
                            sizeof(t->reply), (uintptr_t)&sender);
    return sender == t->service && n >= 2 && t->reply[0] == op ? (int)n : -1;
}
static bool ok(struct dns_transport *t, size_t size, uint8_t op) {
    return exchange(t, size, op) == 2 && t->reply[1] == AETHER_UDP_OK;
}
static bool same(const uint8_t *a, const uint8_t *b) {
    for (unsigned i = 0; i < 16; ++i) if (a[i] != b[i]) return false;
    return true;
}

enum aether_dns_status aether_dns_resolve_aaaa(uint64_t service, const uint8_t server[16],
    uint16_t local_port, uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    uint8_t packet[AETHER_DNS_MAX_MESSAGE];
    struct dns_transport t = {.service = service};
    if (stats) stats->ignored = 0;
    if (!service || !server || !local_port || !timeout_ticks || !answers) return AETHER_DNS_INVALID;
    answers->count = 0; answers->ttl = 0;
    size_t length = aether_dns_query_aaaa(name, id, packet, sizeof(packet));
    if (!length) return AETHER_DNS_INVALID;
    t.message[0] = AETHER_UDP_BIND_QUEUED;
    put16(t.message + 1, local_port);
    int bound = exchange(&t, 3, AETHER_UDP_BIND_QUEUED_RESULT);
    if (bound != 2) return AETHER_DNS_TRANSPORT;
    if (t.reply[1] == AETHER_UDP_BUSY) return AETHER_DNS_BUSY;
    if (t.reply[1] != AETHER_UDP_OK) return AETHER_DNS_TRANSPORT;
    enum aether_dns_status status = AETHER_DNS_TRANSPORT;
    t.message[0] = AETHER_UDP_BEGIN;
    for (unsigned i = 0; i < 16; ++i) t.message[1 + i] = server[i];
    put16(t.message + 17, 53); put16(t.message + 19, (unsigned)length);
    if (!ok(&t, 21, AETHER_UDP_BEGIN_RESULT)) goto close;
    for (size_t offset = 0; offset < length;) {
        size_t count = length - offset;
        if (count > AETHER_UDP_CHUNK_MAX) count = AETHER_UDP_CHUNK_MAX;
        t.message[0] = AETHER_UDP_CHUNK; put16(t.message + 1, (unsigned)offset);
        for (size_t i = 0; i < count; ++i) t.message[3 + i] = packet[offset + i];
        if (!ok(&t, 3 + count, AETHER_UDP_CHUNK_RESULT)) goto close;
        offset += count;
    }
    t.message[0] = AETHER_UDP_COMMIT;
    if (!ok(&t, 1, AETHER_UDP_COMMIT_RESULT)) goto close;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start >= timeout_ticks) {
            status = AETHER_DNS_TIMEOUT; break;
        }
        t.message[0] = AETHER_UDP_RECV;
        int n = exchange(&t, 1, AETHER_UDP_RECV_RESULT);
        if (n == 2 && t.reply[1] == AETHER_UDP_EMPTY) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (n != 24 || t.reply[1] != AETHER_UDP_OK) goto close;
        size_t size = get16(t.reply + 22);
        bool valid = same(t.reply + 2, server) && get16(t.reply + 18) == 53 &&
            get16(t.reply + 20) == local_port && size <= sizeof(packet);
        if (valid) {
            for (size_t offset = 0; offset < size;) {
                t.message[0] = AETHER_UDP_READ; put16(t.message + 1, (unsigned)offset);
                n = exchange(&t, 3, AETHER_UDP_READ_RESULT);
                if (n < 5 || t.reply[1] != AETHER_UDP_OK || get16(t.reply + 2) != offset ||
                    (size_t)(n - 4) > size - offset) goto close;
                for (int i = 4; i < n; ++i) packet[offset++] = t.reply[i];
            }
            status = aether_dns_parse_aaaa(packet, size, name, id, answers);
        }
        t.message[0] = AETHER_UDP_RELEASE;
        if (!ok(&t, 1, AETHER_UDP_RELEASE_RESULT)) { status = AETHER_DNS_TRANSPORT; goto close; }
        if (valid && status != AETHER_DNS_MISMATCH && status != AETHER_DNS_INVALID) break;
        if (stats && stats->ignored != UINT32_MAX) ++stats->ignored;
        status = AETHER_DNS_TRANSPORT;
    }
close:
    t.message[0] = AETHER_UDP_CLOSE;
    if (!ok(&t, 1, AETHER_UDP_CLOSE_RESULT)) status = AETHER_DNS_TRANSPORT;
    return status;
}

enum aether_dns_status aether_dns_resolve_aaaa_auto(uint64_t service, uint16_t local_port,
    uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    if (stats) stats->ignored = 0;
    if (!service || !local_port || !name || !timeout_ticks || !answers) return AETHER_DNS_INVALID;
    answers->count = 0; answers->ttl = 0;
    struct dns_transport t = {.service = service};
    enum aether_dns_status last = AETHER_DNS_NO_SERVER;
    for (unsigned index = 0; index < AETHER_ROUTER_DNS_COUNT; ++index) {
        t.message[0] = AETHER_ROUTER_QUERY;
        t.message[1] = AETHER_ROUTER_KIND_DNS;
        t.message[2] = (uint8_t)index;
        int n = exchange(&t, 3, AETHER_ROUTER_RESULT);
        if (n != sizeof(struct aether_router_result)) return AETHER_DNS_TRANSPORT;
        if (t.reply[1] == AETHER_ROUTER_EMPTY) break;
        if (t.reply[1] != AETHER_ROUTER_OK) return AETHER_DNS_TRANSPORT;
        uint8_t server[16];
        for (unsigned i = 0; i < 16; ++i) server[i] = t.reply[4 + i];
        struct aether_dns_stats attempt;
        last = aether_dns_resolve_aaaa_with_tcp(service, server, local_port, id, name, timeout_ticks, answers, &attempt);
        if (stats) stats->ignored = UINT32_MAX - stats->ignored < attempt.ignored
            ? UINT32_MAX : stats->ignored + attempt.ignored;
        if (last != AETHER_DNS_TIMEOUT && last != AETHER_DNS_TRANSPORT) return last;
    }
    for (unsigned index = 0; index < AETHER_ROUTER_DNS4_COUNT; ++index) {
        t.message[0] = AETHER_ROUTER_QUERY;
        t.message[1] = AETHER_ROUTER_KIND_DNS4;
        t.message[2] = (uint8_t)index;
        int n = exchange(&t, 3, AETHER_ROUTER_RESULT);
        if (n != sizeof(struct aether_router_result)) return AETHER_DNS_TRANSPORT;
        if (t.reply[1] == AETHER_ROUTER_EMPTY) break;
        if (t.reply[1] != AETHER_ROUTER_OK) return AETHER_DNS_TRANSPORT;
        uint8_t server[4];
        for (unsigned i = 0; i < sizeof(server); ++i) server[i] = t.reply[4 + i];
        struct aether_dns_stats attempt;
        last = aether_dns_resolve_aaaa_ipv4(service, server, local_port, id, name,
                                             timeout_ticks, answers, &attempt);
        if (stats) stats->ignored = UINT32_MAX - stats->ignored < attempt.ignored
            ? UINT32_MAX : stats->ignored + attempt.ignored;
        if (last != AETHER_DNS_TIMEOUT && last != AETHER_DNS_TRANSPORT) return last;
    }
    return last;
}

static void add_ignored(struct aether_dns_stats *stats, unsigned count) {
    if (stats) stats->ignored = UINT32_MAX - stats->ignored < count ? UINT32_MAX : stats->ignored + count;
}

enum aether_dns_status aether_dns_resolve_aaaa_search(uint64_t service, uint16_t local_port,
    uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    char expanded[254];
    if (stats) stats->ignored = 0;
    if (!service || !local_port || !name || !timeout_ticks || !answers) return AETHER_DNS_INVALID;
    unsigned length = 0;
    while (length < sizeof(expanded) && name[length]) {
        if (name[length] == '.') return aether_dns_resolve_aaaa_auto(service, local_port, id, name,
                                                                   timeout_ticks, answers, stats);
        ++length;
    }
    if (!length || length >= sizeof(expanded)) return AETHER_DNS_INVALID;
    struct dns_transport t = {.service = service};
    for (unsigned index = 0; index < AETHER_ROUTER_SEARCH_COUNT; ++index) {
        t.message[0] = AETHER_ROUTER_QUERY;
        t.message[1] = AETHER_ROUTER_KIND_SEARCH;
        t.message[2] = (uint8_t)index;
        int n = exchange(&t, 3, AETHER_ROUTER_RESULT);
        if (n != sizeof(struct aether_router_result)) return AETHER_DNS_TRANSPORT;
        if (t.reply[1] == AETHER_ROUTER_EMPTY) break;
        if (t.reply[1] != AETHER_ROUTER_OK) return AETHER_DNS_TRANSPORT;
        unsigned suffix_length = t.reply[3];
        uint8_t generation[4];
        for (unsigned i = 0; i < 4; ++i) generation[i] = t.reply[4 + i];
        if (!suffix_length || length + 1 + suffix_length >= sizeof(expanded)) continue;
        for (unsigned i = 0; i < length; ++i) expanded[i] = name[i];
        expanded[length] = '.';
        for (unsigned offset = 0; offset < suffix_length;) {
            t.message[0] = AETHER_SEARCH_READ; t.message[1] = (uint8_t)index;
            put16(t.message + 2, offset);
            for (unsigned i = 0; i < 4; ++i) t.message[4 + i] = generation[i];
            n = exchange(&t, 8, AETHER_SEARCH_READ_RESULT);
            if (n < 5 || t.reply[1] != AETHER_ROUTER_OK || get16(t.reply + 2) != offset ||
                (unsigned)(n - 4) > suffix_length - offset) return AETHER_DNS_TRANSPORT;
            for (int i = 4; i < n; ++i) expanded[length + 1 + offset++] = (char)t.reply[i];
        }
        expanded[length + 1 + suffix_length] = 0;
        struct aether_dns_stats attempt;
        enum aether_dns_status status = aether_dns_resolve_aaaa_auto(service, local_port, id, expanded,
                                                                     timeout_ticks, answers, &attempt);
        add_ignored(stats, attempt.ignored);
        if (status != AETHER_DNS_NXDOMAIN && status != AETHER_DNS_NO_DATA) return status;
    }
    struct aether_dns_stats attempt;
    enum aether_dns_status status = aether_dns_resolve_aaaa_auto(service, local_port, id, name,
                                                                 timeout_ticks, answers, &attempt);
    add_ignored(stats, attempt.ignored);
    return status;
}

enum aether_dns_status aether_dns_resolve_aaaa_system(uint64_t service, const char *name,
    uint64_t timeout_ticks, struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    if (stats) stats->ignored = 0;
    if (!service || !name || !timeout_ticks || !answers) return AETHER_DNS_INVALID;
    answers->count = 0; answers->ttl = 0;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        uint8_t random[4];
        if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)random, sizeof(random)) != sizeof(random))
            return AETHER_DNS_NO_ENTROPY;
        uint16_t port = (uint16_t)(49152u + (get16(random) & 0x3fffu));
        uint16_t id = (uint16_t)get16(random + 2);
        enum aether_dns_status status = aether_dns_resolve_aaaa_search(service, port, id, name,
                                                                       timeout_ticks, answers, stats);
        if (status != AETHER_DNS_BUSY) return status;
    }
    return AETHER_DNS_BUSY;
}
