#include "ipv4_route.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
    return 1; \
} } while (0)

int main(void) {
    struct aether_dhcp4_config config = {
        .address = {192, 0, 2, 42}, .netmask = {255, 255, 255, 0},
        .router = {192, 0, 2, 1}
    };
    const uint8_t local[4] = {192, 0, 2, 42};
    const uint8_t peer[4] = {192, 0, 2, 53};
    const uint8_t remote[4] = {198, 51, 100, 9};
    uint8_t source[4], next_hop[4];
    CHECK(aether_ipv4_route_select(&config, local, source, next_hop) == AETHER_IPV4_ROUTE_LOCAL);
    CHECK(!memcmp(source, config.address, 4) && !memcmp(next_hop, local, 4));
    CHECK(aether_ipv4_route_select(&config, peer, source, next_hop) == AETHER_IPV4_ROUTE_ON_LINK);
    CHECK(!memcmp(next_hop, peer, 4));
    CHECK(aether_ipv4_route_select(&config, remote, source, next_hop) == AETHER_IPV4_ROUTE_GATEWAY);
    CHECK(!memcmp(next_hop, config.router, 4));
    memset(config.router, 0, 4);
    CHECK(aether_ipv4_route_select(&config, remote, source, next_hop) == AETHER_IPV4_ROUTE_NO_ROUTE);
    config.router[0] = 198; config.router[1] = 51; config.router[2] = 100; config.router[3] = 1;
    CHECK(aether_ipv4_route_select(&config, remote, source, next_hop) == AETHER_IPV4_ROUTE_NO_ROUTE);
    config.router[0] = 192; config.router[1] = 0; config.router[2] = 2; config.router[3] = 1;
    CHECK(aether_ipv4_route_select(&config, (const uint8_t[4]){224, 0, 0, 1}, source, next_hop) ==
          AETHER_IPV4_ROUTE_INVALID);
    memset(config.netmask, 0, 4);
    CHECK(aether_ipv4_route_select(&config, peer, source, next_hop) == AETHER_IPV4_ROUTE_INVALID);
    config.netmask[0] = 255; config.netmask[1] = 0; config.netmask[2] = 255; config.netmask[3] = 0;
    CHECK(aether_ipv4_route_select(&config, peer, source, next_hop) == AETHER_IPV4_ROUTE_INVALID);
    puts("IPv4 local, on-link, gateway and no-route selection passed");
    return 0;
}
