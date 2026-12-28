#include "ipv4_arp.h"
#include "net_packet.h"

#define ARP_PACKET_SIZE 28u
#define ETHERNET_BROADCAST 0xffu

static uint16_t read16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static void write16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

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

static bool valid_unicast_mac(const uint8_t mac[6]) {
    return !zero(mac, 6) && !(mac[0] & 1u);
}

static size_t build(uint16_t operation, const uint8_t mac[6],
                    const uint8_t sender_ipv4[4], const uint8_t target_mac[6],
                    const uint8_t target_ipv4[4], uint8_t *frame, size_t capacity) {
    const size_t size = AETHER_ETHERNET_HEADER_SIZE + ARP_PACKET_SIZE;
    if (!mac || !sender_ipv4 || !target_mac || !target_ipv4 || !frame ||
        capacity < size || !valid_unicast_mac(mac) ||
        zero(target_ipv4, 4)) return 0;
    if (operation == AETHER_ARP_REPLY &&
        (!valid_unicast_mac(target_mac) || zero(sender_ipv4, 4))) return 0;

    if (operation == AETHER_ARP_REQUEST) {
        for (unsigned i = 0; i < 6; ++i) frame[i] = ETHERNET_BROADCAST;
    } else {
        copy(frame, target_mac, 6);
    }
    copy(frame + 6, mac, 6);
    write16(frame + 12, AETHER_ETHERNET_TYPE_ARP);
    uint8_t *arp = frame + AETHER_ETHERNET_HEADER_SIZE;
    write16(arp, 1);                         /* Ethernet hardware */
    write16(arp + 2, AETHER_ETHERNET_TYPE_IPV4);
    arp[4] = 6;
    arp[5] = 4;
    write16(arp + 6, operation);
    copy(arp + 8, mac, 6);
    copy(arp + 14, sender_ipv4, 4);
    copy(arp + 18, target_mac, 6);
    copy(arp + 24, target_ipv4, 4);
    return size;
}

bool aether_arp_parse(const uint8_t *frame, size_t length,
                      struct aether_arp_packet *packet) {
    struct aether_ethernet_frame ethernet;
    if (!frame || !packet || !aether_ethernet_parse(frame, length, &ethernet) ||
        ethernet.type != AETHER_ETHERNET_TYPE_ARP || ethernet.payload_length < ARP_PACKET_SIZE)
        return false;
    const uint8_t *arp = ethernet.payload;
    uint16_t operation = read16(arp + 6);
    if (read16(arp) != 1 || read16(arp + 2) != AETHER_ETHERNET_TYPE_IPV4 ||
        arp[4] != 6 || arp[5] != 4 ||
        (operation != AETHER_ARP_REQUEST && operation != AETHER_ARP_REPLY) ||
        zero(arp + 24, 4) || !valid_unicast_mac(arp + 8) ||
        !equal(ethernet.source, arp + 8, 6)) return false;
    if (operation == AETHER_ARP_REPLY &&
        (!valid_unicast_mac(arp + 18) || zero(arp + 14, 4))) return false;

    packet->operation = operation;
    copy(packet->sender_mac, arp + 8, 6);
    copy(packet->sender_ipv4, arp + 14, 4);
    copy(packet->target_mac, arp + 18, 6);
    copy(packet->target_ipv4, arp + 24, 4);
    return true;
}

size_t aether_arp_request(const uint8_t mac[6], const uint8_t sender_ipv4[4],
                          const uint8_t target_ipv4[4], uint8_t *frame,
                          size_t capacity) {
    static const uint8_t unknown_mac[6] = {0};
    return build(AETHER_ARP_REQUEST, mac, sender_ipv4, unknown_mac,
                 target_ipv4, frame, capacity);
}

size_t aether_arp_reply(const uint8_t mac[6], const uint8_t sender_ipv4[4],
                        const uint8_t target_mac[6], const uint8_t target_ipv4[4],
                        uint8_t *frame, size_t capacity) {
    return build(AETHER_ARP_REPLY, mac, sender_ipv4, target_mac,
                 target_ipv4, frame, capacity);
}
