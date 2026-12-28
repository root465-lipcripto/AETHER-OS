#ifndef AETHER_IPV4_ACD_H
#define AETHER_IPV4_ACD_H

#include "ipv4_arp.h"

enum aether_ipv4_acd_state {
    AETHER_IPV4_ACD_IDLE,
    AETHER_IPV4_ACD_PROBING,
    AETHER_IPV4_ACD_ANNOUNCING,
    AETHER_IPV4_ACD_ACTIVE,
    AETHER_IPV4_ACD_CONFLICT
};

struct aether_ipv4_acd {
    enum aether_ipv4_acd_state state;
    uint8_t address[4];
    uint64_t next_action;
    unsigned probes_sent;
};

#define AETHER_IPV4_ACD_TICKS_PER_SECOND 100u
#define AETHER_IPV4_ACD_PROBE_COUNT 3u

void aether_ipv4_acd_start(struct aether_ipv4_acd *acd, const uint8_t address[4], uint64_t now);
size_t aether_ipv4_acd_tick(struct aether_ipv4_acd *acd, const uint8_t mac[6], uint64_t now,
                            uint8_t *frame, size_t capacity);
bool aether_ipv4_acd_receive(struct aether_ipv4_acd *acd, const uint8_t own_mac[6],
                             const struct aether_arp_packet *packet);

#endif
