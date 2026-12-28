#ifndef AETHER_TCP_SERVICE_H
#define AETHER_TCP_SERVICE_H
#include "tcp_stream.h"
#include "ipv6_route.h"
#include "ipv6_control.h"

/* The service owns the single network receive queue. These helpers share it. */
size_t aether_tcp_service_command(uint64_t owner, const uint8_t *message, size_t size,
    const struct aether_router_state *routers, const struct aether_slaac *slaac,
    const uint8_t local[16], uint64_t now, uint8_t reply[64]);
size_t aether_tcp_service_tick(const struct aether_router_state *routers,
    const struct aether_slaac *slaac, struct aether_neighbor_cache *cache,
    const uint8_t mac[6], const uint8_t local[16], uint64_t now, uint8_t *frame, size_t capacity);
bool aether_tcp_service_neighbor(struct aether_neighbor_cache *cache, const uint8_t *frame,
    size_t length, const uint8_t mac[6], const uint8_t local[16], uint64_t now);
void aether_tcp_service_input(const struct aether_tcp_segment *segment,
    const struct aether_router_state *routers, const struct aether_slaac *slaac,
    const uint8_t local[16], uint64_t now);
bool aether_tcp_service_packet_too_big(const struct aether_ipv6_packet_too_big *packet,
    const struct aether_router_state *routers, uint64_t now);
#endif
