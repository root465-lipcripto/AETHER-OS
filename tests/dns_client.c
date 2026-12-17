#include "include/aether.h"
#include "include/router_protocol.h"
#include "dns.h"
#include "dns_cache.h"

static struct aether_dns_answers answers;
static struct aether_dns_stats stats;
static struct aether_dns_cache cache;

static bool check_search_chunks(uint64_t service) {
    struct aether_router_query query = {.operation = AETHER_ROUTER_QUERY,
                                         .kind = AETHER_ROUTER_KIND_SEARCH, .index = 1};
    struct aether_router_result result;
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query) ||
        aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result, sizeof(result),
                     (uintptr_t)&sender) != sizeof(result) || sender != service ||
        result.operation != AETHER_ROUTER_RESULT || result.status != AETHER_ROUTER_OK ||
        result.prefix_length != 68) return false;
    uint8_t request[8] = {AETHER_SEARCH_READ, 1, 0, 0};
    uint8_t reply[64];
    for (unsigned i = 0; i < 4; ++i) request[4 + i] = result.address[i];
    for (unsigned offset = 0; offset < result.prefix_length;) {
        request[2] = (uint8_t)(offset >> 8); request[3] = (uint8_t)offset;
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request)) != sizeof(request))
            return false;
        int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)reply, sizeof(reply),
                                 (uintptr_t)&sender);
        if (sender != service || n < 5 || reply[0] != AETHER_SEARCH_READ_RESULT ||
            reply[1] != AETHER_ROUTER_OK || reply[2] || reply[3] != offset ||
            (unsigned)(n - 4) > result.prefix_length - offset) return false;
        for (int i = 4; i < n; ++i, ++offset) {
            char expected = offset < 63 ? 'a' : offset == 63 ? '.' : "test"[offset - 64];
            if (reply[i] != (uint8_t)expected) return false;
        }
    }
    request[4] ^= 1;
    request[2] = request[3] = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request)) != sizeof(request))
        return false;
    return aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)reply, sizeof(reply),
                        (uintptr_t)&sender) == 2 && sender == service &&
           reply[0] == AETHER_SEARCH_READ_RESULT && reply[1] == AETHER_ROUTER_INVALID;
}

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    struct aether_router_query query = {.operation = AETHER_ROUTER_QUERY, .kind = AETHER_ROUTER_KIND_DNS};
    struct aether_router_result discovered;
    struct aether_route_query route = {.operation = AETHER_ROUTE_QUERY};
    struct aether_route_result result;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query));
        if (sent != sizeof(query) ||
            aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&discovered, sizeof(discovered),
                         (uintptr_t)&sender) != sizeof(discovered) || sender != service ||
            discovered.operation != AETHER_ROUTER_RESULT) return 1;
        if (discovered.status == AETHER_ROUTER_OK) {
            for (unsigned i = 0; i < 16; ++i) route.destination[i] = discovered.address[i];
            if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&route, sizeof(route)) != sizeof(route) ||
                aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result, sizeof(result),
                             (uintptr_t)&sender) != sizeof(result) || sender != service ||
                result.operation != AETHER_ROUTE_RESULT) return 1;
            if (result.status == AETHER_ROUTE_STATUS_OK) break;
        }
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start >= 500) return 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (!check_search_chunks(service)) return 1;
    aether_write("AETHER DNS QUERY START\n", 23);
    enum aether_dns_status status = aether_dns_resolve_aaaa_system(service,
        "example", 200, &answers, &stats);
    if (status != AETHER_DNS_OK || !stats.ignored || answers.count != 1 ||
        answers.ttl != 60 || answers.addresses[0][15] != 0x42) return 1;
    /* Select the second advertised server for the standalone timeout check. */
    query.index = 1;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query) ||
        aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&discovered, sizeof(discovered),
                     (uintptr_t)&sender) != sizeof(discovered) || sender != service ||
        discovered.operation != AETHER_ROUTER_RESULT || discovered.status != AETHER_ROUTER_OK) return 1;
    aether_write("AETHER DNS RESOLVE PASS\n", 24);
    status = aether_dns_resolve_aaaa(service, discovered.address, 40000, 0x1235,
        "example.test", 100, &answers, &stats);
    if (status != AETHER_DNS_TIMEOUT || stats.ignored) return 1;
    aether_dns_cache_init(&cache);
    status = aether_dns_resolve_aaaa_cached(&cache, service, discovered.address,
        "example.test", 200, &answers, &stats);
    if (status != AETHER_DNS_OK || answers.count != 1 || answers.ttl != 60 ||
        answers.addresses[0][15] != 0x42) return 1;
    status = aether_dns_resolve_aaaa_cached(&cache, service, discovered.address,
        "EXAMPLE.TEST.", 200, &answers, &stats);
    if (status != AETHER_DNS_OK || answers.count != 1 || answers.ttl > 60 ||
        answers.addresses[0][15] != 0x42 || stats.ignored) return 1;
    status = aether_dns_resolve_aaaa_with_tcp(service, discovered.address, 40002, 0x4567,
        "example.test", 300, &answers, &stats);
    if (status != AETHER_DNS_OK || answers.count != 1 || answers.ttl != 60 ||
        answers.addresses[0][15] != 0x42) return 1;
    status = aether_dns_resolve_aaaa_with_tcp(service, discovered.address, 40003, 0x4568,
        "example.test", 300, &answers, &stats);
    if (status != AETHER_DNS_OK || answers.count != 1 || answers.ttl != 60 ||
        answers.addresses[0][15] != 0x42) return 1;
    status = aether_dns_resolve_aaaa_with_tcp(service, discovered.address, 40004, 0x4569,
        "example.test", 300, &answers, &stats);
    if (status != AETHER_DNS_MISMATCH) return 1;
    status = aether_dns_resolve_aaaa_with_tcp(service, discovered.address, 40005, 0x4570,
        "example.test", 300, &answers, &stats);
    if (status != AETHER_DNS_INVALID) return 1;
    aether_write("AETHER DNS CLIENT PASS\n", 23);
    return 0;
}
