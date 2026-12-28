#ifndef AETHER_IPV4_NEIGHBOR_H
#define AETHER_IPV4_NEIGHBOR_H

#include "ipv4_arp.h"

#define AETHER_IPV4_NEIGHBOR_CACHE_SIZE 8u
#define AETHER_IPV4_NEIGHBOR_REACHABLE_TICKS 3000u
#define AETHER_IPV4_NEIGHBOR_RETRY_TICKS 100u
#define AETHER_IPV4_NEIGHBOR_MAX_PROBES 3u

enum aether_ipv4_neighbor_state {
    AETHER_IPV4_NEIGHBOR_INCOMPLETE,
    AETHER_IPV4_NEIGHBOR_REACHABLE,
    AETHER_IPV4_NEIGHBOR_STALE,
    AETHER_IPV4_NEIGHBOR_FAILED
};

struct aether_ipv4_neighbor_entry {
    uint8_t address[4];
    uint8_t mac[6];
    uint64_t state_since;
    uint64_t last_probe;
    unsigned probes;
    enum aether_ipv4_neighbor_state state;
    bool valid;
};

struct aether_ipv4_neighbor_cache {
    struct aether_ipv4_neighbor_entry entries[AETHER_IPV4_NEIGHBOR_CACHE_SIZE];
    unsigned next;
    unsigned poll_next;
};

bool aether_ipv4_neighbor_lookup(struct aether_ipv4_neighbor_cache *cache,
                                 const uint8_t address[4], uint64_t now, uint8_t mac[6]);
bool aether_ipv4_neighbor_resolve(struct aether_ipv4_neighbor_cache *cache,
                                  const uint8_t address[4], uint64_t now);
bool aether_ipv4_neighbor_failed(const struct aether_ipv4_neighbor_cache *cache,
                                 const uint8_t address[4]);
void aether_ipv4_neighbor_learn(struct aether_ipv4_neighbor_cache *cache,
                                const struct aether_arp_packet *packet, uint64_t now);
/* Emits at most one due broadcast ARP request. Exhausted entries become FAILED. */
size_t aether_ipv4_neighbor_poll(struct aether_ipv4_neighbor_cache *cache, uint64_t now,
                                 const uint8_t local_mac[6], const uint8_t local_ipv4[4],
                                 uint8_t *frame, size_t capacity);

#endif
