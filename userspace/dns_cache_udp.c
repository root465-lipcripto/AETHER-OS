#include "dns_cache.h"
#include "include/aether.h"

enum aether_dns_status aether_dns_resolve_aaaa_cached(struct aether_dns_cache *cache,
    uint64_t service, const uint8_t server[16], const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats) {
    if (stats) stats->ignored = 0;
    if (!cache || !service || !server || !name || !timeout_ticks || !answers) return AETHER_DNS_INVALID;
    answers->count = 0; answers->ttl = 0;
    uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    if (aether_dns_cache_lookup(cache, server, name, now, answers)) return AETHER_DNS_OK;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        uint8_t random[4];
        if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)random, sizeof(random)) != sizeof(random))
            return AETHER_DNS_NO_ENTROPY;
        uint16_t port = (uint16_t)(49152u + (((unsigned)random[0] << 8 | random[1]) & 0x3fffu));
        uint16_t id = (uint16_t)((unsigned)random[2] << 8 | random[3]);
        enum aether_dns_status status = aether_dns_resolve_aaaa_with_tcp(service, server, port, id, name,
                                                                  timeout_ticks, answers, stats);
        if (status == AETHER_DNS_BUSY) continue;
        if (status == AETHER_DNS_OK)
            (void)aether_dns_cache_store(cache, server, name,
                (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS), answers);
        return status;
    }
    return AETHER_DNS_BUSY;
}
