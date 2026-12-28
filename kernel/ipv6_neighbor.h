#ifndef AETHER_IPV6_NEIGHBOR_H
#define AETHER_IPV6_NEIGHBOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_NEIGHBOR_CACHE_SIZE 8u
#define AETHER_NEIGHBOR_REACHABLE_TICKS 3000u
#define AETHER_NEIGHBOR_RETRY_TICKS 100u
#define AETHER_NEIGHBOR_MAX_PROBES 3u
#define AETHER_NEIGHBOR_DELAY_TICKS 500u
#define AETHER_NEIGHBOR_RANDOMIZE_TICKS (3u * 60u * 60u * 100u)

enum aether_neighbor_state {
    AETHER_NEIGHBOR_REACHABLE, AETHER_NEIGHBOR_STALE,
    AETHER_NEIGHBOR_DELAY, AETHER_NEIGHBOR_PROBE
};

struct aether_neighbor_entry {
    uint8_t address[16];
    uint8_t mac[6];
    uint64_t state_since;
    uint64_t last_probe;
    enum aether_neighbor_state state;
    unsigned probes;
    bool valid;
};

struct aether_neighbor_cache {
    struct aether_neighbor_entry entries[AETHER_NEIGHBOR_CACHE_SIZE];
    unsigned next;
    unsigned poll_next;
    uint32_t reachable_ticks;
    uint32_t retransmit_ticks;
    uint32_t reachable_base_ms;
    uint64_t reachable_sampled_at;
};

bool aether_neighbor_on_link(const uint8_t address[16]);
bool aether_ipv6_unicast(const uint8_t address[16]);
size_t aether_neighbor_solicit(const uint8_t mac[6], const uint8_t local[16],
                               const uint8_t target[16], uint8_t *frame, size_t capacity);
bool aether_neighbor_advertisement(const uint8_t *frame, size_t length,
                                   const uint8_t mac[6], const uint8_t local[16],
                                   const uint8_t target[16], uint8_t result[6]);
bool aether_neighbor_lookup(struct aether_neighbor_cache *cache, const uint8_t address[16],
                             uint64_t now, uint8_t mac[6]);
void aether_neighbor_confirm(struct aether_neighbor_cache *cache, const uint8_t address[16],
                              const uint8_t mac[6], uint64_t now);
void aether_neighbor_learn_stale(struct aether_neighbor_cache *cache, const uint8_t address[16],
                                 const uint8_t mac[6], uint64_t now);
bool aether_neighbor_reachability(struct aether_neighbor_cache *cache,
                                    const uint8_t address[16], const uint8_t mac[6], uint64_t now);
bool aether_neighbor_reachable_sample_due(const struct aether_neighbor_cache *cache,
                                           uint32_t base_ms, uint64_t now);
uint32_t aether_neighbor_randomized_reachable_ms(uint32_t base_ms, uint16_t sample);
void aether_neighbor_update_timers_ms(struct aether_neighbor_cache *cache,
                                       uint32_t base_ms, uint32_t retransmit_ms,
                                       uint16_t sample, bool random_available, uint64_t now);
uint32_t aether_neighbor_retransmit_ticks(const struct aether_neighbor_cache *cache);
/* Returns one due unicast probe, or zero. Call repeatedly in the service loop. */
size_t aether_neighbor_poll(struct aether_neighbor_cache *cache, uint64_t now,
                             const uint8_t mac[6], const uint8_t local[16],
                             uint8_t *frame, size_t capacity);
bool aether_neighbor_refresh(struct aether_neighbor_cache *cache, const uint8_t *frame,
                               size_t length, const uint8_t mac[6], const uint8_t local[16],
                               uint64_t now);
#endif
