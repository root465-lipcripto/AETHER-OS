#include "ipv6_route.h"
#include "ipv6_neighbor.h"

static void copy(uint8_t *d, const uint8_t *s, unsigned n) {
    for (unsigned i = 0; i < n; ++i) d[i] = s[i];
}
static unsigned common(const uint8_t *a, const uint8_t *b) {
    unsigned n = 0;
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t diff = a[i] ^ b[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (diff & (0x80u >> bit)) return n;
            ++n;
        }
    }
    return n;
}
bool aether_ipv6_on_link(const struct aether_router_state *routers, const uint8_t address[16], uint64_t now) {
    if (!aether_ipv6_unicast(address)) return false;
    static const uint8_t loopback[16] = {[15] = 1};
    if (common(address, loopback) == 128) return false;
    if (aether_neighbor_on_link(address)) return true;
    if (!routers) return false;
    for (unsigned i = 0; i < AETHER_PREFIX_COUNT; ++i) {
        const struct aether_prefix_entry *p = &routers->prefixes[i];
        if (p->on_link && aether_router_remaining(p->on_link_lifetime, p->on_link_since, now) &&
            common(address, p->prefix) >= p->length) return true;
    }
    return false;
}

unsigned aether_ipv6_route(const struct aether_router_state *routers, const struct aether_slaac *slaac,
                            const uint8_t link_local[16], const uint8_t destination[16], uint64_t now,
                            uint8_t source[16], uint8_t next_hop[16]) {
    if (!routers || !slaac || !aether_neighbor_on_link(link_local) || !destination || !source || !next_hop)
        return AETHER_ROUTE_INVALID;
    bool link_scope = aether_neighbor_on_link(destination) ||
        (destination[0] == 0xff && (destination[1] & 15u) <= 2 && (destination[1] & 15u) != 0);
    bool multicast = destination[0] == 0xff;
    if ((!multicast && !aether_ipv6_unicast(destination)) || (multicast && !(destination[1] & 15u)))
        return AETHER_ROUTE_INVALID;
    static const uint8_t loopback[16] = {[15] = 1};
    if (!multicast && common(destination, loopback) == 128) {
        copy(source, loopback, 16); copy(next_hop, loopback, 16); return AETHER_ROUTE_LOCAL;
    }
    if (multicast && (destination[1] & 15u) == 1) {
        copy(source, link_local, 16); copy(next_hop, destination, 16); return AETHER_ROUTE_LOCAL;
    }
    if (!multicast && common(destination, link_local) == 128) {
        copy(source, link_local, 16); copy(next_hop, destination, 16); return AETHER_ROUTE_LOCAL;
    }
    for (unsigned i = 0; !multicast && i < AETHER_SLAAC_COUNT; ++i) {
        const struct aether_slaac_address *a = &slaac->addresses[i];
        if ((a->state == AETHER_SLAAC_PREFERRED || a->state == AETHER_SLAAC_DEPRECATED) &&
            aether_slaac_remaining(a->valid_seconds, a->valid_since, now) && common(destination, a->address) == 128) {
            copy(source, a->address, 16); copy(next_hop, destination, 16); return AETHER_ROUTE_LOCAL;
        }
    }
    if (link_scope) {
        copy(source, link_local, 16); copy(next_hop, destination, 16);
        return multicast ? AETHER_ROUTE_MULTICAST : AETHER_ROUTE_OK;
    }
    if (!multicast && aether_ipv6_on_link(routers, destination, now)) copy(next_hop, destination, 16);
    else if (multicast) copy(next_hop, destination, 16);
    else {
        const struct aether_router_entry *best = 0;
        for (unsigned i = 0; i < AETHER_ROUTER_COUNT; ++i) {
            const struct aether_router_entry *r = &routers->routers[i];
            if (r->valid && aether_router_remaining(r->lifetime, r->since, now) &&
                (!best || r->preference > best->preference)) best = r;
        }
        if (!best) return AETHER_ROUTE_NO_ROUTE;
        copy(next_hop, best->address, 16);
    }
    const struct aether_slaac_address *best = 0;
    unsigned best_match = 0;
    for (unsigned i = 0; i < AETHER_SLAAC_COUNT; ++i) {
        const struct aether_slaac_address *a = &slaac->addresses[i];
        if ((a->state != AETHER_SLAAC_PREFERRED && a->state != AETHER_SLAAC_DEPRECATED) ||
            !aether_slaac_remaining(a->valid_seconds, a->valid_since, now)) continue;
        bool preferred = aether_slaac_remaining(a->preferred_seconds, a->preferred_since, now) != 0;
        bool best_preferred = best && aether_slaac_remaining(best->preferred_seconds, best->preferred_since, now);
        unsigned match = common(a->address, destination);
        if (!best || match == 128 || (best_match != 128 &&
            (preferred > best_preferred || (preferred == best_preferred && match > best_match)))) {
            best = a; best_match = match;
        }
    }
    if (!best) return AETHER_ROUTE_NO_SOURCE;
    copy(source, best->address, 16);
    return multicast ? AETHER_ROUTE_MULTICAST : AETHER_ROUTE_OK;
}
