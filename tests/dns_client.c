#include "include/aether.h"
#include "include/router_protocol.h"
#include "dns.h"

static struct aether_dns_answers answers;
static struct aether_dns_stats stats;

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
    aether_write("AETHER DNS QUERY START\n", 23);
    enum aether_dns_status status = aether_dns_resolve_aaaa_auto(service, 40000, 0x1234,
        "example.test", 200, &answers, &stats);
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
    aether_write("AETHER DNS CLIENT PASS\n", 23);
    return 0;
}
