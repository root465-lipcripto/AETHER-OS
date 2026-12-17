#ifndef AETHER_IPV6_ROUTE_H
#define AETHER_IPV6_ROUTE_H
#include "ipv6_slaac.h"
#include "ipv6_neighbor.h"
#define AETHER_ROUTE_OK 0u
#define AETHER_ROUTE_NO_ROUTE 1u
#define AETHER_ROUTE_NO_SOURCE 2u
#define AETHER_ROUTE_INVALID 3u
#define AETHER_ROUTE_MULTICAST 4u
#define AETHER_ROUTE_LOCAL 5u
bool aether_ipv6_on_link(const struct aether_router_state *routers, const uint8_t address[16], uint64_t now);
unsigned aether_ipv6_route(const struct aether_router_state *routers, const struct aether_slaac *slaac,
                            const uint8_t link_local[16], const uint8_t destination[16], uint64_t now,
                            uint8_t source[16], uint8_t next_hop[16]);
#endif
