#include "ipv6_slaac.h"
#include "ipv6_control.h"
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
/* Round up so a fractional second never shortens an existing lifetime. */
uint32_t aether_slaac_remaining(uint32_t seconds, uint64_t since, uint64_t now) {
    if (seconds == UINT32_MAX) return seconds;
    uint64_t elapsed = (now - since) / AETHER_ROUTER_TICKS_PER_SECOND;
    return elapsed >= seconds ? 0 : seconds - (uint32_t)elapsed;
}
#define remaining aether_slaac_remaining

void aether_slaac_tick(struct aether_slaac *state, uint64_t now) {
    if (!state) return;
    for (unsigned i = 0; i < AETHER_SLAAC_COUNT; ++i) {
        struct aether_slaac_address *a = &state->addresses[i];
        if (a->state == AETHER_SLAAC_EMPTY) continue;
        if (!remaining(a->valid_seconds, a->valid_since, now)) {
            a->state = AETHER_SLAAC_EMPTY; continue;
        }
        if (a->state == AETHER_SLAAC_TENTATIVE && a->dad_sent && now - a->dad_since >= AETHER_SLAAC_DAD_TICKS)
            a->state = remaining(a->preferred_seconds, a->preferred_since, now)
                ? AETHER_SLAAC_PREFERRED : AETHER_SLAAC_DEPRECATED;
        if (a->state == AETHER_SLAAC_PREFERRED && !remaining(a->preferred_seconds, a->preferred_since, now))
            a->state = AETHER_SLAAC_DEPRECATED;
        else if (a->state == AETHER_SLAAC_DEPRECATED && remaining(a->preferred_seconds, a->preferred_since, now))
            a->state = AETHER_SLAAC_PREFERRED;
    }
}

void aether_slaac_advertisement(struct aether_slaac *state, const uint8_t *frame, size_t length,
                                 const uint8_t link_local[16], uint64_t now) {
    struct aether_ethernet_frame eth;
    struct aether_ipv6_packet ip;
    if (!state || !link_local || !aether_ethernet_parse(frame, length, &eth) ||
        !aether_ipv6_parse(&eth, &ip) || ip.extension_count || ip.next_header != 58 ||
        ip.payload_length < 16 || ip.payload[0] != 134) return;
    aether_slaac_tick(state, now);
    for (size_t off = 16; off < ip.payload_length;) {
        const uint8_t *opt = ip.payload + off;
        if (ip.payload_length - off < 2 || !opt[1]) return;
        size_t size = (size_t)opt[1] * 8;
        if (size > ip.payload_length - off) return;
        off += size;
        if (opt[0] != 3 || size != 32 || opt[2] != 64 || !(opt[3] & 0x40u) ||
            opt[16] == 0xff || (opt[16] == 0xfe && (opt[17] & 0xc0u) == 0x80u)) continue;
        uint32_t valid = read32(opt + 4), preferred = read32(opt + 8);
        if (preferred > valid) continue;
        uint8_t address[16];
        copy(address, opt + 16, 8); copy(address + 8, link_local + 8, 8);
        struct aether_slaac_address *entry = 0, *empty = 0;
        for (unsigned i = 0; i < AETHER_SLAAC_COUNT; ++i) {
            struct aether_slaac_address *a = &state->addresses[i];
            if (a->state != AETHER_SLAAC_EMPTY && equal(a->address, address, 16)) { entry = a; break; }
            if (!empty && a->state == AETHER_SLAAC_EMPTY) empty = a;
        }
        if (!entry) {
            if (!valid || !empty) continue;
            entry = empty;
            copy(entry->address, address, 16);
            entry->state = AETHER_SLAAC_TENTATIVE;
            entry->dad_sent = false;
            entry->valid_seconds = valid; entry->valid_since = now;
        } else {
            uint32_t left = remaining(entry->valid_seconds, entry->valid_since, now);
            /* RFC 4862 section 5.5.3(e), unauthenticated advertisements. */
            if (valid > 7200 || valid > left) {
                entry->valid_seconds = valid; entry->valid_since = now;
            } else if (left > 7200) {
                entry->valid_seconds = 7200; entry->valid_since = now;
            }
        }
        entry->preferred_seconds = preferred; entry->preferred_since = now;
    }
    aether_slaac_tick(state, now);
}

size_t aether_slaac_probe(struct aether_slaac *state, const uint8_t mac[6], uint64_t now,
                            uint8_t *frame, size_t capacity) {
    if (!state) return 0;
    for (unsigned i = 0; i < AETHER_SLAAC_COUNT; ++i) {
        struct aether_slaac_address *a = &state->addresses[i];
        if (a->state != AETHER_SLAAC_TENTATIVE || a->dad_sent) continue;
        size_t size = aether_ipv6_dad_probe(mac, a->address, frame, capacity);
        if (size) { a->dad_sent = true; a->dad_since = now; }
        return size;
    }
    return 0;
}

void aether_slaac_receive(struct aether_slaac *state, const uint8_t *frame, size_t length,
                           const uint8_t mac[6]) {
    if (!state) return;
    for (unsigned i = 0; i < AETHER_SLAAC_COUNT; ++i) {
        struct aether_slaac_address *a = &state->addresses[i];
        if (a->state == AETHER_SLAAC_TENTATIVE && a->dad_sent &&
            aether_ipv6_dad_conflict(frame, length, mac, a->address))
            a->state = AETHER_SLAAC_DUPLICATE;
    }
}
