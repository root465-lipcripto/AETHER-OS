#ifndef AETHER_DNS_CACHE_H
#define AETHER_DNS_CACHE_H
#include "dns.h"

#define AETHER_DNS_CACHE_CAPACITY 8u
#define AETHER_DNS_CACHE_TICKS_PER_SECOND 100u

/* Caller-owned cache. Initialize before use and synchronize access if shared. */
struct aether_dns_cache_entry {
    uint8_t server[16], name[255];
    uint16_t name_length;
    bool used;
    uint64_t stored_at;
    struct aether_dns_answers answers;
};
struct aether_dns_cache {
    struct aether_dns_cache_entry entries[AETHER_DNS_CACHE_CAPACITY];
    unsigned next;
};
void aether_dns_cache_init(struct aether_dns_cache *cache);
/* Names are compared in canonical DNS wire form. Only positive answers are cached. */
bool aether_dns_cache_lookup(struct aether_dns_cache *cache, const uint8_t server[16],
    const char *name, uint64_t now, struct aether_dns_answers *answers);
bool aether_dns_cache_store(struct aether_dns_cache *cache, const uint8_t server[16],
    const char *name, uint64_t now, const struct aether_dns_answers *answers);
/* Resolves against one explicit server, using system randomness on cache misses. */
enum aether_dns_status aether_dns_resolve_aaaa_cached(struct aether_dns_cache *cache,
    uint64_t service, const uint8_t server[16], const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
#endif
