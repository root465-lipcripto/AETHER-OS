#ifndef AETHER_IPV6_ROUTER_H
#define AETHER_IPV6_ROUTER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_ROUTER_COUNT 4u
#define AETHER_PREFIX_COUNT 8u
#define AETHER_RDNSS_COUNT 8u
#define AETHER_DNSSL_COUNT 6u
#define AETHER_DNSSL_NAME_MAX 253u
#define AETHER_ROUTER_TICKS_PER_SECOND 100u
struct aether_router_entry {
    uint8_t address[16];
    uint64_t since;
    uint32_t lifetime;
    int8_t preference;
    bool valid;
};
struct aether_prefix_entry {
    uint8_t prefix[16], length;
    uint64_t on_link_since, autonomous_since;
    uint32_t on_link_lifetime, autonomous_lifetime, preferred_lifetime;
    bool on_link, autonomous;
};
struct aether_rdnss_entry {
    uint8_t address[16];
    uint64_t since;
    uint32_t lifetime;
};
struct aether_dnssl_entry {
    char name[AETHER_DNSSL_NAME_MAX + 1];
    uint64_t since;
    uint32_t lifetime;
    uint8_t length;
};
struct aether_router_state {
    struct aether_router_entry routers[AETHER_ROUTER_COUNT];
    struct aether_prefix_entry prefixes[AETHER_PREFIX_COUNT];
    struct aether_rdnss_entry dns[AETHER_RDNSS_COUNT];
    unsigned dns_count;
    struct aether_dnssl_entry search[AETHER_DNSSL_COUNT];
    unsigned search_count;
    uint32_t search_generation;
    uint32_t mtu, reachable_ms, retrans_ms;
    uint8_t hop_limit;
    uint8_t last_ra_source[16], last_ra_link_address[6];
    bool last_ra_has_link_address, managed_config, other_config;
};
size_t aether_router_solicit(const uint8_t mac[6], const uint8_t local[16],
                              uint8_t *frame, size_t capacity);
bool aether_router_advertisement(struct aether_router_state *state, const uint8_t *frame,
                                 size_t length, const uint8_t mac[6], const uint8_t local[16],
                                 uint64_t now);
uint32_t aether_router_remaining(uint32_t lifetime, uint64_t since, uint64_t now);
void aether_router_expire(struct aether_router_state *state, uint64_t now);
#endif
