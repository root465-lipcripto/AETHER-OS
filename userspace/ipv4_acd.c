#include "ipv4_acd.h"

static void copy(uint8_t *destination, const uint8_t *source, size_t length) {
    for (size_t i = 0; i < length; ++i) destination[i] = source[i];
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t length) {
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return false;
    return true;
}

static bool zero(const uint8_t *bytes, size_t length) {
    for (size_t i = 0; i < length; ++i) if (bytes[i]) return false;
    return true;
}

void aether_ipv4_acd_start(struct aether_ipv4_acd *acd, const uint8_t address[4], uint64_t now) {
    if (!acd || !address || zero(address, 4)) return;
    *acd = (struct aether_ipv4_acd){.state = AETHER_IPV4_ACD_PROBING, .next_action = now};
    copy(acd->address, address, 4);
}

size_t aether_ipv4_acd_tick(struct aether_ipv4_acd *acd, const uint8_t mac[6], uint64_t now,
                            uint8_t *frame, size_t capacity) {
    static const uint8_t zero_address[4] = {0};
    if (!acd || acd->state != AETHER_IPV4_ACD_PROBING || now < acd->next_action) return 0;
    if (acd->probes_sent < AETHER_IPV4_ACD_PROBE_COUNT) {
        size_t length = aether_arp_request(mac, zero_address, acd->address, frame, capacity);
        if (!length) return 0;
        ++acd->probes_sent;
        acd->next_action = now + AETHER_IPV4_ACD_TICKS_PER_SECOND;
        if (acd->probes_sent == AETHER_IPV4_ACD_PROBE_COUNT)
            acd->next_action += 200; /* defend the quiet interval after the final probe */
        return length;
    }
    size_t length = aether_arp_request(mac, acd->address, acd->address, frame, capacity);
    if (!length) return 0;
    acd->state = AETHER_IPV4_ACD_ACTIVE;
    return length;
}

bool aether_ipv4_acd_receive(struct aether_ipv4_acd *acd, const uint8_t own_mac[6],
                             const struct aether_arp_packet *packet) {
    if (!acd || !own_mac || !packet ||
        (acd->state != AETHER_IPV4_ACD_PROBING && acd->state != AETHER_IPV4_ACD_ANNOUNCING &&
         acd->state != AETHER_IPV4_ACD_ACTIVE) || equal(packet->sender_mac, own_mac, 6)) return false;
    bool claims_address = !zero(packet->sender_ipv4, 4) && equal(packet->sender_ipv4, acd->address, 4);
    bool probes_address = zero(packet->sender_ipv4, 4) && equal(packet->target_ipv4, acd->address, 4);
    if (!claims_address && !probes_address) return false;
    acd->state = AETHER_IPV4_ACD_CONFLICT;
    return true;
}
