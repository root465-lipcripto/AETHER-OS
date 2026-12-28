#include "ipv4_route.h"

static bool zero(const uint8_t *address) {
    return !(address[0] | address[1] | address[2] | address[3]);
}

static bool unicast(const uint8_t address[4]) {
    return !zero(address) && address[0] < 224 && address[0] != 127;
}

static bool equal(const uint8_t *a, const uint8_t *b) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

static bool same_subnet(const uint8_t *a, const uint8_t *b, const uint8_t *mask) {
    for (unsigned i = 0; i < 4; ++i)
        if ((a[i] & mask[i]) != (b[i] & mask[i])) return false;
    return true;
}

static bool valid_mask(const uint8_t mask[4]) {
    bool saw_zero = false;
    unsigned bits = 0;
    for (unsigned i = 0; i < 4; ++i) {
        for (int bit = 7; bit >= 0; --bit) {
            bool set = (mask[i] & (1u << bit)) != 0;
            if (set && saw_zero) return false;
            if (set) ++bits;
            else saw_zero = true;
        }
    }
    return bits != 0 && bits < 31;
}

enum aether_ipv4_route_status aether_ipv4_route_select(
    const struct aether_dhcp4_config *config, const uint8_t destination[4],
    uint8_t source[4], uint8_t next_hop[4]) {
    if (!config || !destination || !source || !next_hop ||
        !unicast(config->address) || !unicast(destination) || !valid_mask(config->netmask))
        return AETHER_IPV4_ROUTE_INVALID;
    for (unsigned i = 0; i < 4; ++i) source[i] = config->address[i];
    if (equal(destination, config->address)) {
        for (unsigned i = 0; i < 4; ++i) next_hop[i] = destination[i];
        return AETHER_IPV4_ROUTE_LOCAL;
    }
    if (same_subnet(destination, config->address, config->netmask)) {
        for (unsigned i = 0; i < 4; ++i) next_hop[i] = destination[i];
        return AETHER_IPV4_ROUTE_ON_LINK;
    }
    if (!unicast(config->router) || !same_subnet(config->router, config->address, config->netmask))
        return AETHER_IPV4_ROUTE_NO_ROUTE;
    for (unsigned i = 0; i < 4; ++i) next_hop[i] = config->router[i];
    return AETHER_IPV4_ROUTE_GATEWAY;
}
