#include "ipv4_neighbor.h"

static void copy(uint8_t *destination, const uint8_t *source, size_t length) {
    for (size_t i = 0; i < length; ++i) destination[i] = source[i];
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t length) {
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return false;
    return true;
}

static bool zero(const uint8_t *bytes, size_t length) {
    for (size_t i = 0; i < length; ++i) if (bytes[i]) return false;
    return true;
}

static bool valid_ipv4(const uint8_t address[4]) {
    return !zero(address, 4) && address[0] < 224 && address[0] != 127;
}

static bool valid_mac(const uint8_t mac[6]) {
    return !zero(mac, 6) && !(mac[0] & 1u);
}

static struct aether_ipv4_neighbor_entry *find(struct aether_ipv4_neighbor_cache *cache,
                                                const uint8_t address[4]) {
    for (unsigned i = 0; i < AETHER_IPV4_NEIGHBOR_CACHE_SIZE; ++i) {
        struct aether_ipv4_neighbor_entry *entry = &cache->entries[i];
        if (entry->valid && equal(entry->address, address, 4)) return entry;
    }
    return 0;
}

static struct aether_ipv4_neighbor_entry *allocate(struct aether_ipv4_neighbor_cache *cache,
                                                    const uint8_t address[4], uint64_t now) {
    struct aether_ipv4_neighbor_entry *entry = find(cache, address);
    if (!entry) {
        entry = &cache->entries[cache->next % AETHER_IPV4_NEIGHBOR_CACHE_SIZE];
        cache->next = (cache->next + 1) % AETHER_IPV4_NEIGHBOR_CACHE_SIZE;
    }
    *entry = (struct aether_ipv4_neighbor_entry){
        .state = AETHER_IPV4_NEIGHBOR_INCOMPLETE,
        .state_since = now,
        .valid = true
    };
    copy(entry->address, address, 4);
    return entry;
}

bool aether_ipv4_neighbor_lookup(struct aether_ipv4_neighbor_cache *cache,
                                 const uint8_t address[4], uint64_t now, uint8_t mac[6]) {
    if (!cache || !address || !mac || !valid_ipv4(address)) return false;
    struct aether_ipv4_neighbor_entry *entry = find(cache, address);
    if (!entry || entry->state == AETHER_IPV4_NEIGHBOR_INCOMPLETE ||
        entry->state == AETHER_IPV4_NEIGHBOR_FAILED) return false;
    if (entry->state == AETHER_IPV4_NEIGHBOR_REACHABLE &&
        now >= entry->state_since && now - entry->state_since >= AETHER_IPV4_NEIGHBOR_REACHABLE_TICKS)
        entry->state = AETHER_IPV4_NEIGHBOR_STALE;
    copy(mac, entry->mac, 6);
    return true;
}

bool aether_ipv4_neighbor_resolve(struct aether_ipv4_neighbor_cache *cache,
                                  const uint8_t address[4], uint64_t now) {
    if (!cache || !address || !valid_ipv4(address)) return false;
    struct aether_ipv4_neighbor_entry *entry = find(cache, address);
    if (entry && (entry->state == AETHER_IPV4_NEIGHBOR_REACHABLE ||
                  entry->state == AETHER_IPV4_NEIGHBOR_STALE ||
                  entry->state == AETHER_IPV4_NEIGHBOR_INCOMPLETE)) return true;
    allocate(cache, address, now);
    return true;
}

bool aether_ipv4_neighbor_failed(const struct aether_ipv4_neighbor_cache *cache,
                                 const uint8_t address[4]) {
    if (!cache || !address || !valid_ipv4(address)) return false;
    for (unsigned i = 0; i < AETHER_IPV4_NEIGHBOR_CACHE_SIZE; ++i) {
        const struct aether_ipv4_neighbor_entry *entry = &cache->entries[i];
        if (entry->valid && equal(entry->address, address, 4))
            return entry->state == AETHER_IPV4_NEIGHBOR_FAILED;
    }
    return false;
}

void aether_ipv4_neighbor_learn(struct aether_ipv4_neighbor_cache *cache,
                                const struct aether_arp_packet *packet, uint64_t now) {
    if (!cache || !packet || (packet->operation != AETHER_ARP_REQUEST &&
        packet->operation != AETHER_ARP_REPLY) || !valid_ipv4(packet->sender_ipv4) ||
        !valid_mac(packet->sender_mac)) return;
    struct aether_ipv4_neighbor_entry *entry = find(cache, packet->sender_ipv4);
    if (!entry) {
        entry = &cache->entries[cache->next % AETHER_IPV4_NEIGHBOR_CACHE_SIZE];
        cache->next = (cache->next + 1) % AETHER_IPV4_NEIGHBOR_CACHE_SIZE;
    }
    *entry = (struct aether_ipv4_neighbor_entry){
        .state = AETHER_IPV4_NEIGHBOR_REACHABLE,
        .state_since = now,
        .valid = true
    };
    copy(entry->address, packet->sender_ipv4, 4);
    copy(entry->mac, packet->sender_mac, 6);
}

size_t aether_ipv4_neighbor_poll(struct aether_ipv4_neighbor_cache *cache, uint64_t now,
                                 const uint8_t local_mac[6], const uint8_t local_ipv4[4],
                                 uint8_t *frame, size_t capacity) {
    if (!cache || !local_mac || !valid_mac(local_mac) || !local_ipv4 ||
        !valid_ipv4(local_ipv4) || !frame) return 0;
    for (unsigned n = 0; n < AETHER_IPV4_NEIGHBOR_CACHE_SIZE; ++n) {
        unsigned index = (cache->poll_next + n) % AETHER_IPV4_NEIGHBOR_CACHE_SIZE;
        struct aether_ipv4_neighbor_entry *entry = &cache->entries[index];
        if (!entry->valid || entry->state != AETHER_IPV4_NEIGHBOR_INCOMPLETE ||
            (entry->probes && (now < entry->last_probe ||
                               now - entry->last_probe < AETHER_IPV4_NEIGHBOR_RETRY_TICKS))) continue;
        if (entry->probes >= AETHER_IPV4_NEIGHBOR_MAX_PROBES) {
            entry->state = AETHER_IPV4_NEIGHBOR_FAILED;
            entry->state_since = now;
            continue;
        }
        size_t length = aether_arp_request(local_mac, local_ipv4, entry->address, frame, capacity);
        if (!length) return 0;
        ++entry->probes;
        entry->last_probe = now;
        cache->poll_next = (index + 1) % AETHER_IPV4_NEIGHBOR_CACHE_SIZE;
        return length;
    }
    return 0;
}
