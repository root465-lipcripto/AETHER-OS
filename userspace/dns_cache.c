#include "dns_cache.h"

static bool canonical(const char *name, uint8_t wire[255], size_t *length) {
    uint8_t query[271];
    size_t n = aether_dns_query_aaaa(name, 0, query, sizeof(query));
    if (!n) return false;
    *length = n - 16;
    for (size_t i = 0; i < *length; ++i) wire[i] = query[12 + i];
    return true;
}
static bool matches(const struct aether_dns_cache_entry *e, const uint8_t server[16],
                    const uint8_t *name, size_t length) {
    if (!e->used || e->name_length != length) return false;
    for (unsigned i = 0; i < 16; ++i) if (e->server[i] != server[i]) return false;
    for (size_t i = 0; i < length; ++i) if (e->name[i] != name[i]) return false;
    return true;
}
static bool expired(const struct aether_dns_cache_entry *e, uint64_t now) {
    return now - e->stored_at >= (uint64_t)e->answers.ttl * AETHER_DNS_CACHE_TICKS_PER_SECOND;
}
void aether_dns_cache_init(struct aether_dns_cache *cache) {
    if (!cache) return;
    cache->next = 0;
    for (unsigned i = 0; i < AETHER_DNS_CACHE_CAPACITY; ++i) cache->entries[i].used = false;
}
bool aether_dns_cache_lookup(struct aether_dns_cache *cache, const uint8_t server[16],
    const char *name, uint64_t now, struct aether_dns_answers *answers) {
    uint8_t wire[255];
    size_t length;
    if (!cache || !server || !answers || !canonical(name, wire, &length)) return false;
    for (unsigned i = 0; i < AETHER_DNS_CACHE_CAPACITY; ++i) {
        struct aether_dns_cache_entry *e = &cache->entries[i];
        if (!matches(e, server, wire, length)) continue;
        if (expired(e, now)) { e->used = false; return false; }
        answers->count = e->answers.count;
        answers->ttl = (uint32_t)(((uint64_t)e->answers.ttl * AETHER_DNS_CACHE_TICKS_PER_SECOND -
            (now - e->stored_at)) / AETHER_DNS_CACHE_TICKS_PER_SECOND);
        for (size_t j = 0; j < answers->count; ++j)
            for (unsigned k = 0; k < 16; ++k) answers->addresses[j][k] = e->answers.addresses[j][k];
        return true;
    }
    return false;
}
bool aether_dns_cache_store(struct aether_dns_cache *cache, const uint8_t server[16],
    const char *name, uint64_t now, const struct aether_dns_answers *answers) {
    uint8_t wire[255];
    size_t length;
    if (!cache || !server || !answers || !answers->ttl || !answers->count ||
        answers->count > AETHER_DNS_MAX_ADDRESSES || !canonical(name, wire, &length)) return false;
    unsigned selected = AETHER_DNS_CACHE_CAPACITY;
    for (unsigned i = 0; i < AETHER_DNS_CACHE_CAPACITY; ++i) {
        unsigned index = (cache->next + i) % AETHER_DNS_CACHE_CAPACITY;
        struct aether_dns_cache_entry *e = &cache->entries[index];
        if (matches(e, server, wire, length)) { selected = index; break; }
        if (selected == AETHER_DNS_CACHE_CAPACITY && (!e->used || expired(e, now))) selected = index;
    }
    if (selected == AETHER_DNS_CACHE_CAPACITY) selected = cache->next;
    struct aether_dns_cache_entry *e = &cache->entries[selected];
    e->used = false;
    for (unsigned i = 0; i < 16; ++i) e->server[i] = server[i];
    for (size_t i = 0; i < length; ++i) e->name[i] = wire[i];
    e->name_length = (uint16_t)length;
    e->stored_at = now;
    e->answers.count = answers->count;
    e->answers.ttl = answers->ttl;
    for (size_t j = 0; j < answers->count; ++j)
        for (unsigned k = 0; k < 16; ++k) e->answers.addresses[j][k] = answers->addresses[j][k];
    e->used = true;
    cache->next = (selected + 1) % AETHER_DNS_CACHE_CAPACITY;
    return true;
}
