#ifndef AETHER_ROUTER_PROTOCOL_H
#define AETHER_ROUTER_PROTOCOL_H
#include <stdint.h>
#define AETHER_ROUTER_QUERY 4u
#define AETHER_ROUTER_RESULT 5u
#define AETHER_ROUTE_QUERY 8u
#define AETHER_ROUTE_RESULT 9u
#define AETHER_ROUTE_STATUS_OK 0u
#define AETHER_ROUTE_STATUS_NO_ROUTE 1u
#define AETHER_ROUTE_STATUS_NO_SOURCE 2u
#define AETHER_ROUTE_STATUS_INVALID 3u
#define AETHER_ROUTE_STATUS_MULTICAST 4u
#define AETHER_ROUTE_STATUS_LOCAL 5u
#define AETHER_ROUTER_KIND_DEFAULT 0u
#define AETHER_ROUTER_KIND_PREFIX 1u
#define AETHER_ROUTER_KIND_ADDRESS 2u
#define AETHER_ROUTER_KIND_DNS 3u
#define AETHER_ROUTER_DNS_COUNT 8u
#define AETHER_ROUTER_KIND_SEARCH 4u
#define AETHER_ROUTER_SEARCH_COUNT 6u
#define AETHER_ROUTER_KIND_DNS4 5u
#define AETHER_ROUTER_DNS4_COUNT 4u
#define AETHER_SEARCH_READ 33u
#define AETHER_SEARCH_READ_RESULT 34u
#define AETHER_ADDRESS_TENTATIVE 1u
#define AETHER_ADDRESS_PREFERRED 2u
#define AETHER_ADDRESS_DEPRECATED 3u
#define AETHER_ADDRESS_DUPLICATE 4u
#define AETHER_ROUTER_OK 0u
#define AETHER_ROUTER_EMPTY 1u
#define AETHER_ROUTER_INVALID 2u
#define AETHER_PREFIX_ON_LINK 1u
#define AETHER_PREFIX_AUTONOMOUS 2u
/* Multi-byte integers are big endian. */
struct aether_router_query { uint8_t operation, kind, index; };
struct aether_router_result {
    uint8_t operation, status, flags, prefix_length;
    uint8_t address[16], valid_seconds[4], preferred_seconds[4], mtu[4];
};
struct aether_route_query { uint8_t operation, destination[16]; };
struct aether_route_result { uint8_t operation, status, source[16], next_hop[16]; };
#endif
