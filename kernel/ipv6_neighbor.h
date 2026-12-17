#ifndef AETHER_IPV6_NEIGHBOR_H
#define AETHER_IPV6_NEIGHBOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_NEIGHBOR_CACHE_SIZE 8u
#define AETHER_NEIGHBOR_REACHABLE_TICKS 3000u
#define AETHER_NEIGHBOR_RETRY_TICKS 100u
#define AETHER_NEIGHBOR_MAX_PROBES 3u

struct aether_neighbor_entry {
    uint8_t address[16];
    uint8_t mac[6];
    uint64_t confirmed_at;
    bool valid;
};

struct aether_neighbor_cache {
    struct aether_neighbor_entry entries[AETHER_NEIGHBOR_CACHE_SIZE];
    unsigned next;
};

bool aether_neighbor_on_link(const uint8_t address[16]);
size_t aether_neighbor_solicit(const uint8_t mac[6], const uint8_t local[16],
                               const uint8_t target[16], uint8_t *frame, size_t capacity);
bool aether_neighbor_advertisement(const uint8_t *frame, size_t length,
                                   const uint8_t mac[6], const uint8_t local[16],
                                   const uint8_t target[16], uint8_t result[6]);
bool aether_neighbor_lookup(struct aether_neighbor_cache *cache, const uint8_t address[16],
                             uint64_t now, uint8_t mac[6]);
void aether_neighbor_confirm(struct aether_neighbor_cache *cache, const uint8_t address[16],
                              const uint8_t mac[6], uint64_t now);
#endif
