#include "ipv6_route.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "route test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
    const uint8_t ll[16] = {0xfe, 0x80, [15] = 2};
    const uint8_t dst[16] = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 9};
    const uint8_t remote[16] = {0x20, 1, 0x0d, 0xb8, 0, 9, [15] = 1};
    uint8_t source[16], hop[16];
    struct aether_router_state routers = {0};
    struct aether_slaac slaac = {0};
    CHECK(aether_ipv6_route(&routers, &slaac, ll, dst, 0, source, hop) == AETHER_ROUTE_NO_ROUTE);
    routers.routers[0].valid = true; routers.routers[0].lifetime = 60;
    routers.routers[0].address[0] = 0xfe; routers.routers[0].address[1] = 0x80; routers.routers[0].address[15] = 1;
    routers.prefixes[0].on_link = true; routers.prefixes[0].length = 64;
    routers.prefixes[0].on_link_lifetime = 10;
    memcpy(routers.prefixes[0].prefix, dst, 8);
    CHECK(aether_ipv6_on_link(&routers, dst, 0));
    CHECK(!aether_ipv6_on_link(&routers, remote, 0));
    CHECK(!aether_ipv6_on_link(&routers, dst, 1000));
    routers.prefixes[0].on_link = false; routers.prefixes[0].autonomous = true;
    CHECK(!aether_ipv6_on_link(&routers, dst, 0));
    routers.prefixes[0].on_link = true;
    CHECK(aether_ipv6_route(&routers, &slaac, ll, dst, 0, source, hop) == AETHER_ROUTE_NO_SOURCE);
    struct aether_slaac_address *a = &slaac.addresses[0];
    memcpy(a->address, dst, 16); a->address[15] = 2;
    a->state = AETHER_SLAAC_PREFERRED; a->valid_seconds = 100; a->preferred_seconds = 50;
    CHECK(aether_ipv6_route(&routers, &slaac, ll, dst, 0, source, hop) == AETHER_ROUTE_OK);
    CHECK(!memcmp(source, a->address, 16) && !memcmp(hop, dst, 16));
    CHECK(aether_ipv6_route(&routers, &slaac, ll, remote, 0, source, hop) == AETHER_ROUTE_OK);
    CHECK(!memcmp(hop, routers.routers[0].address, 16));
    CHECK(aether_ipv6_route(&routers, &slaac, ll, a->address, 0, source, hop) == AETHER_ROUTE_LOCAL);
    CHECK(aether_ipv6_route(&routers, &slaac, ll, remote, 6000, source, hop) == AETHER_ROUTE_NO_ROUTE);
    struct aether_slaac_address *b = &slaac.addresses[1];
    memcpy(b->address, dst, 16); b->address[5] = 9; b->address[15] = 3;
    b->state = AETHER_SLAAC_PREFERRED; b->valid_seconds = 100; b->preferred_seconds = 50;
    a->preferred_seconds = 0; a->state = AETHER_SLAAC_DEPRECATED;
    CHECK(aether_ipv6_route(&routers, &slaac, ll, dst, 0, source, hop) == AETHER_ROUTE_OK);
    CHECK(!memcmp(source, b->address, 16));
    const uint8_t multicast[16] = {0xff, 2, [15] = 1};
    CHECK(aether_ipv6_route(&routers, &slaac, ll, multicast, 0, source, hop) == AETHER_ROUTE_MULTICAST);
    CHECK(!memcmp(source, ll, 16));
    const uint8_t loopback[16] = {[15] = 1};
    CHECK(aether_ipv6_route(&routers, &slaac, ll, loopback, 0, source, hop) == AETHER_ROUTE_LOCAL);
    puts("IPv6 route and source selection tests passed");
    return 0;
}
