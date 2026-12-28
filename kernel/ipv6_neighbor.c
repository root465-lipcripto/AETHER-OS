#include "ipv6_neighbor.h"
#include "ipv6_control.h"
#include "net_packet.h"

static void copy(uint8_t *to, const uint8_t *from, size_t length) {
    for (size_t i = 0; i < length; ++i) to[i] = from[i];
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t length) {
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return false;
    return true;
}
static bool valid_mac(const uint8_t mac[6]) {
    static const uint8_t zero[6] = {0};
    return !(mac[0] & 1u) && !equal(mac, zero, 6);
}

static uint32_t milliseconds_to_ticks(uint32_t milliseconds, uint32_t fallback) {
    if (!milliseconds) return fallback;
    uint32_t ticks = milliseconds / 10u + (milliseconds % 10u != 0);
    return ticks ? ticks : 1u;
}

bool aether_neighbor_reachable_sample_due(const struct aether_neighbor_cache *cache,
                                           uint32_t base_ms, uint64_t now) {
    return cache && base_ms && (cache->reachable_base_ms != base_ms ||
        (now >= cache->reachable_sampled_at &&
         now - cache->reachable_sampled_at >= AETHER_NEIGHBOR_RANDOMIZE_TICKS));
}

uint32_t aether_neighbor_randomized_reachable_ms(uint32_t base_ms, uint16_t sample) {
    uint64_t minimum = base_ms / 2u;
    uint64_t maximum = (uint64_t)base_ms + base_ms / 2u;
    if (!minimum && base_ms) minimum = 1;
    uint64_t value = minimum + ((maximum - minimum) * sample) / UINT16_MAX;
    return value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
}

void aether_neighbor_update_timers_ms(struct aether_neighbor_cache *cache,
                                       uint32_t base_ms, uint32_t retransmit_ms,
                                       uint16_t sample, bool random_available, uint64_t now) {
    if (!cache) return;
    if (aether_neighbor_reachable_sample_due(cache, base_ms, now)) {
        uint32_t reachable_ms = random_available
            ? aether_neighbor_randomized_reachable_ms(base_ms, sample) : base_ms;
        cache->reachable_ticks = milliseconds_to_ticks(reachable_ms, AETHER_NEIGHBOR_REACHABLE_TICKS);
        cache->reachable_base_ms = base_ms;
        cache->reachable_sampled_at = now;
    }
    if (retransmit_ms)
        cache->retransmit_ticks = milliseconds_to_ticks(retransmit_ms, AETHER_NEIGHBOR_RETRY_TICKS);
}

uint32_t aether_neighbor_retransmit_ticks(const struct aether_neighbor_cache *cache) {
    return cache && cache->retransmit_ticks ? cache->retransmit_ticks : AETHER_NEIGHBOR_RETRY_TICKS;
}

static uint32_t reachable_ticks(const struct aether_neighbor_cache *cache) {
    return cache && cache->reachable_ticks ? cache->reachable_ticks : AETHER_NEIGHBOR_REACHABLE_TICKS;
}

bool aether_neighbor_on_link(const uint8_t address[16]) {
    return address && address[0] == 0xfe && (address[1] & 0xc0u) == 0x80u;
}

bool aether_ipv6_unicast(const uint8_t address[16]) {
    if (!address || address[0] == 0xff) return false;
    uint8_t bits = 0;
    for (unsigned i = 0; i < 16; ++i) bits |= address[i];
    return bits != 0;
}

size_t aether_neighbor_solicit(const uint8_t mac[6], const uint8_t local[16],
                               const uint8_t target[16], uint8_t *frame, size_t capacity) {
    if (!mac || !local || !target || !frame || capacity < 86 ||
        !aether_neighbor_on_link(local) || !aether_ipv6_unicast(target) ||
        equal(local, target, 16) || !valid_mac(mac)) return 0;
    /* The DAD frame supplies the solicited-node destination and base headers. */
    if (!aether_ipv6_dad_probe(mac, target, frame, capacity)) return 0;
    copy(frame + 22, local, 16);
    frame[18] = 0; frame[19] = 32;
    frame[56] = frame[57] = 0;
    frame[78] = 1; frame[79] = 1;
    copy(frame + 80, mac, 6);
    uint16_t sum = aether_icmpv6_checksum(local, frame + 38, frame + 54, 32);
    frame[56] = (uint8_t)(sum >> 8); frame[57] = (uint8_t)sum;
    return 86;
}

static bool parse_advertisement(const uint8_t *frame, size_t length,
                                   const uint8_t mac[6], const uint8_t local[16],
                                   const uint8_t target[16], uint8_t result[6],
                                   bool *has_mac, uint8_t *flags) {
    struct aether_ethernet_frame eth;
    struct aether_ipv6_packet ip;
    if (!frame || !mac || !local || !target || !result || !aether_ipv6_unicast(target) ||
        !aether_ethernet_parse(frame, length, &eth) || !aether_ipv6_parse(&eth, &ip) ||
        ip.extension_count || !ip.upper_layer_available || ip.next_header != 58 ||
        ip.hop_limit != 255 || ip.payload_length < 24 || !valid_mac(eth.source) ||
        !aether_ipv6_unicast(ip.source) ||
        ip.payload[0] != 136 || ip.payload[1] ||
        !equal(ip.payload + 8, target, 16) ||
        aether_icmpv6_checksum(ip.source, ip.destination, ip.payload, ip.payload_length)) return false;
    static const uint8_t all_nodes[16] = {0xff, 2, [15] = 1};
    static const uint8_t all_nodes_mac[6] = {0x33, 0x33, 0, 0, 0, 1};
    bool unicast = equal(eth.destination, mac, 6) && equal(ip.destination, local, 16);
    bool multicast = equal(eth.destination, all_nodes_mac, 6) && equal(ip.destination, all_nodes, 16);
    if ((!unicast && !multicast) || (multicast && (ip.payload[4] & 0x40u))) return false;
    const uint8_t *found = 0;
    for (size_t offset = 24; offset < ip.payload_length;) {
        if (ip.payload_length - offset < 2 || !ip.payload[offset + 1]) return false;
        size_t size = (size_t)ip.payload[offset + 1] * 8u;
        if (size > ip.payload_length - offset) return false;
        if (ip.payload[offset] == 2) {
            if (found || size != 8 || !valid_mac(ip.payload + offset + 2)) return false;
            found = ip.payload + offset + 2;
        }
        offset += size;
    }
    *has_mac = found != 0;
    *flags = ip.payload[4];
    if (found) copy(result, found, 6);
    return true;
}

bool aether_neighbor_advertisement(const uint8_t *frame, size_t length,
                                   const uint8_t mac[6], const uint8_t local[16],
                                   const uint8_t target[16], uint8_t result[6]) {
    bool has_mac = false;
    uint8_t flags = 0;
    return parse_advertisement(frame, length, mac, local, target, result, &has_mac, &flags) &&
           has_mac && (flags & 0x40u);
}

bool aether_neighbor_lookup(struct aether_neighbor_cache *cache, const uint8_t address[16],
                             uint64_t now, uint8_t mac[6]) {
    if (!cache || !address || !mac) return false;
    for (unsigned i = 0; i < AETHER_NEIGHBOR_CACHE_SIZE; ++i) {
        struct aether_neighbor_entry *entry = &cache->entries[i];
        if (!entry->valid || !equal(entry->address, address, 16)) continue;
        if (entry->state == AETHER_NEIGHBOR_REACHABLE &&
            now - entry->state_since >= reachable_ticks(cache))
            entry->state = AETHER_NEIGHBOR_STALE;
        if (entry->state == AETHER_NEIGHBOR_STALE) {
            entry->state = AETHER_NEIGHBOR_DELAY;
            entry->state_since = now;
        }
        copy(mac, entry->mac, 6);
        return true;
    }
    return false;
}

void aether_neighbor_confirm(struct aether_neighbor_cache *cache, const uint8_t address[16],
                              const uint8_t mac[6], uint64_t now) {
    if (!cache || !aether_ipv6_unicast(address) || !mac || !valid_mac(mac)) return;
    unsigned slot = cache->next % AETHER_NEIGHBOR_CACHE_SIZE;
    for (unsigned i = 0; i < AETHER_NEIGHBOR_CACHE_SIZE; ++i) {
        if (cache->entries[i].valid && equal(cache->entries[i].address, address, 16)) {
            slot = i;
            break;
        }
    }
    struct aether_neighbor_entry *entry = &cache->entries[slot];
    copy(entry->address, address, 16);
    copy(entry->mac, mac, 6);
    entry->state_since = now;
    entry->state = AETHER_NEIGHBOR_REACHABLE;
    entry->probes = 0;
    entry->last_probe = 0;
    entry->valid = true;
    cache->next = (slot + 1) % AETHER_NEIGHBOR_CACHE_SIZE;
}

void aether_neighbor_learn_stale(struct aether_neighbor_cache *cache, const uint8_t address[16],
                                 const uint8_t mac[6], uint64_t now) {
    if (!cache || !aether_neighbor_on_link(address) || !mac || !valid_mac(mac)) return;
    unsigned slot = cache->next % AETHER_NEIGHBOR_CACHE_SIZE;
    bool found = false;
    for (unsigned i = 0; i < AETHER_NEIGHBOR_CACHE_SIZE; ++i) {
        if (cache->entries[i].valid && equal(cache->entries[i].address, address, 16)) {
            slot = i;
            found = true;
            break;
        }
    }
    struct aether_neighbor_entry *entry = &cache->entries[slot];
    if (found && equal(entry->mac, mac, 6)) return;
    copy(entry->address, address, 16);
    copy(entry->mac, mac, 6);
    entry->state_since = now;
    entry->state = AETHER_NEIGHBOR_STALE;
    entry->probes = 0;
    entry->last_probe = 0;
    entry->valid = true;
    cache->next = (slot + 1) % AETHER_NEIGHBOR_CACHE_SIZE;
}

bool aether_neighbor_reachability(struct aether_neighbor_cache *cache,
                                    const uint8_t address[16], const uint8_t mac[6], uint64_t now) {
    if (!cache || !address || !mac) return false;
    for (unsigned i = 0; i < AETHER_NEIGHBOR_CACHE_SIZE; ++i) {
        struct aether_neighbor_entry *entry = &cache->entries[i];
        if (!entry->valid || !equal(entry->address, address, 16) || !equal(entry->mac, mac, 6)) continue;
        entry->state = AETHER_NEIGHBOR_REACHABLE;
        entry->state_since = now;
        entry->probes = 0;
        return true;
    }
    return false;
}

size_t aether_neighbor_poll(struct aether_neighbor_cache *cache, uint64_t now,
                             const uint8_t mac[6], const uint8_t local[16],
                             uint8_t *frame, size_t capacity) {
    if (!cache || !mac || !local || !frame || capacity < 86) return 0;
    for (unsigned n = 0; n < AETHER_NEIGHBOR_CACHE_SIZE; ++n) {
        unsigned i = (cache->poll_next + n) % AETHER_NEIGHBOR_CACHE_SIZE;
        struct aether_neighbor_entry *entry = &cache->entries[i];
        if (!entry->valid) continue;
        if (entry->state == AETHER_NEIGHBOR_DELAY && now - entry->state_since >= AETHER_NEIGHBOR_DELAY_TICKS) {
            entry->state = AETHER_NEIGHBOR_PROBE;
            entry->probes = 0;
        }
        if (entry->state != AETHER_NEIGHBOR_PROBE ||
            (entry->probes && now - entry->last_probe < aether_neighbor_retransmit_ticks(cache))) continue;
        if (entry->probes >= AETHER_NEIGHBOR_MAX_PROBES) {
            entry->valid = false;
            continue;
        }
        size_t length = aether_neighbor_solicit(mac, local, entry->address, frame, capacity);
        if (!length) { entry->valid = false; continue; }
        copy(frame, entry->mac, 6);
        copy(frame + 38, entry->address, 16);
        frame[56] = frame[57] = 0;
        uint16_t sum = aether_icmpv6_checksum(local, entry->address, frame + 54, 32);
        frame[56] = (uint8_t)(sum >> 8); frame[57] = (uint8_t)sum;
        ++entry->probes;
        entry->last_probe = now;
        cache->poll_next = (i + 1) % AETHER_NEIGHBOR_CACHE_SIZE;
        return length;
    }
    return 0;
}

bool aether_neighbor_refresh(struct aether_neighbor_cache *cache, const uint8_t *frame,
                               size_t length, const uint8_t mac[6], const uint8_t local[16],
                               uint64_t now) {
    if (!cache) return false;
    for (unsigned i = 0; i < AETHER_NEIGHBOR_CACHE_SIZE; ++i) {
        struct aether_neighbor_entry *entry = &cache->entries[i];
        uint8_t resolved[6], flags = 0;
        bool has_mac = false;
        if (!entry->valid || !parse_advertisement(frame, length, mac, local, entry->address,
                                                  resolved, &has_mac, &flags)) continue;
        bool changed = has_mac && !equal(entry->mac, resolved, 6);
        if (changed && !(flags & 0x20u)) {
            if (entry->state == AETHER_NEIGHBOR_REACHABLE) entry->state = AETHER_NEIGHBOR_STALE;
            return true;
        }
        if (changed) copy(entry->mac, resolved, 6);
        if (flags & 0x40u) {
            entry->state = AETHER_NEIGHBOR_REACHABLE;
            entry->state_since = now;
            entry->probes = 0;
        } else if (changed) {
            entry->state = AETHER_NEIGHBOR_STALE;
            entry->state_since = now;
            entry->probes = 0;
        }
        return true;
    }
    return false;
}
