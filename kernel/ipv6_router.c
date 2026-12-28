#include "ipv6_router.h"
#include "ipv6_control.h"
#include "ipv6_neighbor.h"
#include "net_packet.h"

static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void write16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static bool valid_link_address(const uint8_t address[6]) {
    static const uint8_t zero[6] = {0};
    return !(address[0] & 1u) && !equal(address, zero, 6);
}

size_t aether_router_solicit(const uint8_t mac[6], const uint8_t local[16],
                              uint8_t *frame, size_t capacity) {
    if (!mac || !local || !frame || capacity < 70 || !aether_neighbor_on_link(local)) return 0;
    const uint8_t dest[16] = {0xff, 2, [15] = 2};
    const uint8_t dest_mac[6] = {0x33, 0x33, 0, 0, 0, 2};
    for (unsigned i = 0; i < 70; ++i) frame[i] = 0;
    copy(frame, dest_mac, 6); copy(frame + 6, mac, 6);
    write16(frame + 12, AETHER_ETHERNET_TYPE_IPV6);
    frame[14] = 0x60; write16(frame + 18, 16); frame[20] = 58; frame[21] = 255;
    copy(frame + 22, local, 16); copy(frame + 38, dest, 16);
    frame[54] = 133; frame[62] = 1; frame[63] = 1; copy(frame + 64, mac, 6);
    write16(frame + 56, aether_icmpv6_checksum(local, dest, frame + 54, 16));
    return 70;
}

uint32_t aether_router_remaining(uint32_t lifetime, uint64_t since, uint64_t now) {
    if (lifetime == UINT32_MAX) return lifetime;
    uint64_t elapsed = (now - since) / AETHER_ROUTER_TICKS_PER_SECOND;
    return elapsed >= lifetime ? 0 : lifetime - (uint32_t)elapsed;
}

static void remove_dns(struct aether_router_state *state, unsigned index) {
    for (unsigned i = index + 1; i < state->dns_count; ++i) state->dns[i - 1] = state->dns[i];
    --state->dns_count;
}

static void remove_search(struct aether_router_state *state, unsigned index) {
    for (unsigned i = index + 1; i < state->search_count; ++i) state->search[i - 1] = state->search[i];
    --state->search_count;
    ++state->search_generation;
}

void aether_router_expire(struct aether_router_state *state, uint64_t now) {
    if (!state) return;
    for (unsigned i = 0; i < state->dns_count;) {
        struct aether_rdnss_entry *d = &state->dns[i];
        if (!aether_router_remaining(d->lifetime, d->since, now)) remove_dns(state, i);
        else ++i;
    }
    for (unsigned i = 0; i < state->search_count;) {
        struct aether_dnssl_entry *d = &state->search[i];
        if (!aether_router_remaining(d->lifetime, d->since, now)) remove_search(state, i);
        else ++i;
    }
    for (unsigned i = 0; i < AETHER_ROUTER_COUNT; ++i)
        if (state->routers[i].valid &&
            !aether_router_remaining(state->routers[i].lifetime, state->routers[i].since, now))
            state->routers[i].valid = false;
    for (unsigned i = 0; i < AETHER_PREFIX_COUNT; ++i) {
        struct aether_prefix_entry *p = &state->prefixes[i];
        if (p->on_link && !aether_router_remaining(p->on_link_lifetime, p->on_link_since, now)) p->on_link = false;
        if (p->autonomous && !aether_router_remaining(p->autonomous_lifetime, p->autonomous_since, now))
            p->autonomous = false;
    }
}

static void update_prefix(struct aether_router_state *state, const uint8_t *opt, uint64_t now) {
    unsigned length = opt[2];
    if (length > 128 || opt[16] == 0xff || (opt[16] == 0xfe && (opt[17] & 0xc0u) == 0x80u)) return;
    uint8_t prefix[16];
    for (unsigned i = 0; i < 16; ++i) {
        unsigned bits = length > i * 8 ? length - i * 8 : 0;
        prefix[i] = opt[16 + i] & (bits >= 8 ? 0xffu : bits ? (0xffu << (8 - bits)) : 0u);
    }
    int slot = -1;
    for (unsigned i = 0; i < AETHER_PREFIX_COUNT; ++i) {
        struct aether_prefix_entry *p = &state->prefixes[i];
        if ((p->on_link || p->autonomous) && p->length == length && equal(p->prefix, prefix, 16)) {
            slot = (int)i; break;
        }
        if (slot < 0 && !p->on_link && !p->autonomous) slot = (int)i;
    }
    if (slot < 0) return;
    struct aether_prefix_entry *p = &state->prefixes[slot];
    if (!p->on_link && !p->autonomous) {
        copy(p->prefix, prefix, 16); p->length = (uint8_t)length;
    }
    uint32_t valid = read32(opt + 4), preferred = read32(opt + 8);
    if (opt[3] & 0x80u) {
        p->on_link = valid != 0; p->on_link_lifetime = valid; p->on_link_since = now;
    }
    /* Ethernet SLAAC uses 64-bit interface identifiers. Store advertisements
       separately from configured addresses and their lifetime policy. */
    if ((opt[3] & 0x40u) && length == 64 && preferred <= valid) {
        p->autonomous = valid != 0; p->autonomous_lifetime = valid;
        p->preferred_lifetime = preferred; p->autonomous_since = now;
    }
}

static void update_dns(struct aether_router_state *state, const uint8_t *opt, uint64_t now) {
    unsigned units = opt[1];
    if (units < 3 || !(units & 1u)) return;
    unsigned count = (units - 1) / 2;
    for (unsigned i = 0; i < count; ++i)
        if (!aether_ipv6_unicast(opt + 8 + i * 16)) return;
    uint32_t lifetime = read32(opt + 4);
    /* Insert in reverse so new addresses retain their advertised order. */
    for (unsigned n = count; n; --n) {
        const uint8_t *address = opt + 8 + (n - 1) * 16;
        unsigned index = 0;
        while (index < state->dns_count && !equal(state->dns[index].address, address, 16)) ++index;
        if (index < state->dns_count) {
            if (!lifetime) remove_dns(state, index);
            else { state->dns[index].since = now; state->dns[index].lifetime = lifetime; }
            continue;
        }
        if (!lifetime) continue;
        if (state->dns_count == AETHER_RDNSS_COUNT) {
            unsigned shortest = 0;
            for (unsigned i = 1; i < state->dns_count; ++i)
                if (aether_router_remaining(state->dns[i].lifetime, state->dns[i].since, now) <=
                    aether_router_remaining(state->dns[shortest].lifetime, state->dns[shortest].since, now))
                    shortest = i;
            remove_dns(state, shortest);
        }
        for (unsigned i = state->dns_count; i; --i) state->dns[i] = state->dns[i - 1];
        copy(state->dns[0].address, address, 16);
        state->dns[0].since = now;
        state->dns[0].lifetime = lifetime;
        ++state->dns_count;
    }
}

/* Decode an uncompressed DNS name into the hostname syntax used by the resolver.
   A zero at the start of a name denotes padding, which must be all zero. */
static bool search_name(const uint8_t *opt, size_t size, size_t *offset,
                        char name[AETHER_DNSSL_NAME_MAX + 1], unsigned *length) {
    size_t at = *offset;
    unsigned used = 0, wire = 0;
    while (at < size) {
        unsigned label = opt[at++];
        if (++wire > 255 || label > 63 || label > size - at) return false;
        if (!label) {
            if (!used) return false;
            name[used] = 0;
            *length = used;
            *offset = at;
            return true;
        }
        wire += label;
        if (wire > 255 || used + label + (used != 0) > AETHER_DNSSL_NAME_MAX) return false;
        if (used) name[used++] = '.';
        for (unsigned i = 0; i < label; ++i) {
            uint8_t c = opt[at++];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + ('a' - 'A'));
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
                return false;
            name[used++] = (char)c;
        }
    }
    return false;
}
static bool search_equal(const struct aether_dnssl_entry *entry, const char *name, unsigned length) {
    if (entry->length != length) return false;
    for (unsigned i = 0; i < length; ++i) if (entry->name[i] != name[i]) return false;
    return true;
}
static void update_search(struct aether_router_state *state, const uint8_t *opt, uint64_t now) {
    size_t size = (size_t)opt[1] * 8;
    if (size < 16) return;
    char name[AETHER_DNSSL_NAME_MAX + 1];
    unsigned length = 0, names = 0;
    size_t at = 8;
    /* Validate the entire option before changing the repository. */
    while (at < size && opt[at]) {
        if (!search_name(opt, size, &at, name, &length)) return;
        ++names;
    }
    if (!names) return;
    for (size_t i = at; i < size; ++i) if (opt[i]) return;
    uint32_t lifetime = read32(opt + 4);
    ++state->search_generation;
    unsigned insert = 0;
    at = 8;
    while (at < size && opt[at]) {
        if (!search_name(opt, size, &at, name, &length)) return;
        unsigned index = 0;
        while (index < state->search_count && !search_equal(&state->search[index], name, length)) ++index;
        if (index < state->search_count) {
            if (!lifetime) {
                remove_search(state, index);
                if (index < insert) --insert;
            } else {
                state->search[index].since = now;
                state->search[index].lifetime = lifetime;
            }
            continue;
        }
        if (!lifetime) continue;
        if (state->search_count == AETHER_DNSSL_COUNT) {
            unsigned shortest = 0;
            for (unsigned i = 1; i < state->search_count; ++i)
                if (aether_router_remaining(state->search[i].lifetime, state->search[i].since, now) <=
                    aether_router_remaining(state->search[shortest].lifetime, state->search[shortest].since, now))
                    shortest = i;
            /* Keep earlier names from this same option ahead of later ones. */
            if (shortest < insert) continue;
            remove_search(state, shortest);
        }
        for (unsigned i = state->search_count; i > insert; --i) state->search[i] = state->search[i - 1];
        struct aether_dnssl_entry *entry = &state->search[insert++];
        for (unsigned i = 0; i <= length; ++i) entry->name[i] = name[i];
        entry->length = (uint8_t)length;
        entry->since = now; entry->lifetime = lifetime;
        ++state->search_count;
    }
}

bool aether_router_advertisement(struct aether_router_state *state, const uint8_t *frame,
                                 size_t length, const uint8_t mac[6], const uint8_t local[16],
                                 uint64_t now) {
    struct aether_ethernet_frame eth;
    struct aether_ipv6_packet ip;
    const uint8_t all_nodes[16] = {0xff, 2, [15] = 1};
    const uint8_t all_nodes_mac[6] = {0x33, 0x33, 0, 0, 0, 1};
    const uint8_t zero_mac[6] = {0};
    if (!state || !frame || !mac || !local || !aether_ethernet_parse(frame, length, &eth) ||
        !aether_ipv6_parse(&eth, &ip) || ip.extension_count || !ip.upper_layer_available ||
        ip.next_header != 58 || ip.hop_limit != 255 || ip.payload_length < 16 ||
        !aether_neighbor_on_link(ip.source) || (eth.source[0] & 1u) || equal(eth.source, zero_mac, 6) ||
        ip.payload[0] != 134 || ip.payload[1] ||
        aether_icmpv6_checksum(ip.source, ip.destination, ip.payload, ip.payload_length)) return false;
    if (!(equal(ip.destination, local, 16) && equal(eth.destination, mac, 6)) &&
        !(equal(ip.destination, all_nodes, 16) && equal(eth.destination, all_nodes_mac, 6))) return false;
    /* Validate the entire option chain before changing any state. */
    bool has_link_address = false;
    uint8_t link_address[6] = {0};
    for (size_t off = 16; off < ip.payload_length;) {
        if (ip.payload_length - off < 2 || !ip.payload[off + 1]) return false;
        size_t size = (size_t)ip.payload[off + 1] * 8;
        if (size > ip.payload_length - off ||
            (ip.payload[off] == 3 && size != 32) ||
            ((ip.payload[off] == 1 || ip.payload[off] == 5) && size != 8)) return false;
        if (ip.payload[off] == 1) {
            if (has_link_address || !valid_link_address(ip.payload + off + 2)) return false;
            for (unsigned i = 0; i < 6; ++i) link_address[i] = ip.payload[off + 2 + i];
            has_link_address = true;
        }
        off += size;
    }
    aether_router_expire(state, now);
    const uint8_t *msg = ip.payload;
    state->managed_config = (msg[5] & 0x80u) != 0;
    state->other_config = (msg[5] & 0x40u) != 0;
    uint32_t lifetime = (uint32_t)msg[6] << 8 | msg[7];
    int slot = -1;
    for (unsigned i = 0; i < AETHER_ROUTER_COUNT; ++i) {
        if (state->routers[i].valid && equal(state->routers[i].address, ip.source, 16)) { slot = (int)i; break; }
        if (slot < 0 && !state->routers[i].valid) slot = (int)i;
    }
    if (slot >= 0) {
        struct aether_router_entry *r = &state->routers[slot];
        copy(r->address, ip.source, 16); r->since = now; r->lifetime = lifetime;
        r->valid = lifetime != 0;
        unsigned prf = (msg[5] >> 3) & 3u;
        r->preference = prf == 1 ? 1 : prf == 3 ? -1 : 0;
    }
    if (msg[4]) state->hop_limit = msg[4];
    if (read32(msg + 8) && read32(msg + 8) <= 3600000u) state->reachable_ms = read32(msg + 8);
    if (read32(msg + 12)) state->retrans_ms = read32(msg + 12);
    for (size_t off = 16; off < ip.payload_length;) {
        const uint8_t *opt = msg + off;
        if (opt[0] == 3) update_prefix(state, opt, now);
        if (opt[0] == 25) update_dns(state, opt, now);
        if (opt[0] == 31) update_search(state, opt, now);
        if (opt[0] == 5) {
            uint32_t mtu = read32(opt + 4);
            if (mtu >= 1280 && mtu <= 1500) state->mtu = mtu;
        }
        off += (size_t)opt[1] * 8;
    }
    for (unsigned i = 0; i < 16; ++i) state->last_ra_source[i] = ip.source[i];
    state->last_ra_has_link_address = has_link_address;
    if (has_link_address)
        for (unsigned i = 0; i < 6; ++i) state->last_ra_link_address[i] = link_address[i];
    return true;
}
