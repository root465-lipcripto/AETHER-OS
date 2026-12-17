#include "include/aether.h"
#include "include/router_protocol.h"
#include "dns.h"

static const uint8_t server[16] = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1};
static struct aether_dns_answers answers;
static struct aether_dns_stats stats;

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    struct aether_route_query route = {.operation = AETHER_ROUTE_QUERY};
    for (unsigned i = 0; i < 16; ++i) route.destination[i] = server[i];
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
    aether_write("AETHER DNS QUERY START\n", 23);
    enum aether_dns_status status = aether_dns_resolve_aaaa(service, server, 40000, 0x1234,
        "example.test", 1000, &answers, &stats);
    if (status != AETHER_DNS_OK || !stats.ignored || answers.count != 1 ||
        answers.ttl != 60 || answers.addresses[0][15] != 0x42) return 1;
    aether_write("AETHER DNS RESOLVE PASS\n", 24);
    status = aether_dns_resolve_aaaa(service, server, 40000, 0x1235,
        "example.test", 100, &answers, &stats);
    if (status != AETHER_DNS_TIMEOUT || stats.ignored) return 1;
    aether_write("AETHER DNS CLIENT PASS\n", 23);
    return 0;
}
