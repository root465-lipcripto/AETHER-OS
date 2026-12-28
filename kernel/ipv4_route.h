#ifndef AETHER_IPV4_ROUTE_H
#define AETHER_IPV4_ROUTE_H

#include <stdint.h>
#include "dhcp4.h"

enum aether_ipv4_route_status {
    AETHER_IPV4_ROUTE_INVALID,
    AETHER_IPV4_ROUTE_LOCAL,
    AETHER_IPV4_ROUTE_ON_LINK,
    AETHER_IPV4_ROUTE_GATEWAY,
    AETHER_IPV4_ROUTE_NO_ROUTE
};

/* Selects an interface source and immediate IPv4 neighbor for a DHCP config. */
enum aether_ipv4_route_status aether_ipv4_route_select(
    const struct aether_dhcp4_config *config, const uint8_t destination[4],
    uint8_t source[4], uint8_t next_hop[4]);

#endif
