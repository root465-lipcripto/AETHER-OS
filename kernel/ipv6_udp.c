#include "ipv6_udp.h"
#include "net_packet.h"

static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static uint16_t read16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void write16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static uint16_t checksum(const uint8_t source[16], const uint8_t destination[16],
                         const uint8_t *udp, size_t length) {
    uint32_t sum = (uint32_t)length + 17u;
    for (unsigned i = 0; i < 16; i += 2) {
        sum += read16(source + i); sum += read16(destination + i);
    }
    for (size_t i = 0; i + 1 < length; i += 2) sum += read16(udp + i);
    if (length & 1u) sum += (uint32_t)udp[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

size_t aether_udp_frame(const uint8_t mac[6], const uint8_t peer_mac[6],
                         const uint8_t source[16], const uint8_t destination[16],
                         uint16_t source_port, uint16_t destination_port, uint8_t hop_limit,
                         const uint8_t *payload, size_t length, uint8_t *frame, size_t capacity) {
    if (!mac || !peer_mac || !source || !destination || !frame || (!payload && length) ||
        !source_port || !destination_port || !hop_limit || length > 1452 || capacity < 62 + length) return 0;
    copy(frame, peer_mac, 6); copy(frame + 6, mac, 6); write16(frame + 12, AETHER_ETHERNET_TYPE_IPV6);
    for (unsigned i = 14; i < 62; ++i) frame[i] = 0;
    frame[14] = 0x60; write16(frame + 18, (uint16_t)(8 + length));
    frame[20] = 17; frame[21] = hop_limit;
    copy(frame + 22, source, 16); copy(frame + 38, destination, 16);
    write16(frame + 54, source_port); write16(frame + 56, destination_port);
    write16(frame + 58, (uint16_t)(8 + length));
    copy(frame + 62, payload, length);
    uint16_t sum = checksum(source, destination, frame + 54, 8 + length);
    write16(frame + 60, sum ? sum : 0xffffu);
    return 62 + length;
}

bool aether_udp_parse(const uint8_t *frame, size_t length, const uint8_t mac[6],
                        struct aether_udp_packet *packet) {
    struct aether_ethernet_frame eth;
    struct aether_ipv6_packet ip;
    static const uint8_t zero_mac[6] = {0};
    if (!frame || !mac || !packet || !aether_ethernet_parse(frame, length, &eth) ||
        !equal(eth.destination, mac, 6) || (eth.source[0] & 1u) || equal(eth.source, zero_mac, 6) ||
        !aether_ipv6_parse(&eth, &ip) || !ip.hop_limit || !ip.upper_layer_available ||
        ip.extension_count || ip.fragmented || ip.next_header != 17 || ip.payload_length < 8 ||
        ip.payload_length > 1460 || read16(ip.payload + 4) != ip.payload_length ||
        !read16(ip.payload + 6) || !read16(ip.payload + 2) ||
        checksum(ip.source, ip.destination, ip.payload, ip.payload_length)) return false;
    copy(packet->source, ip.source, 16); copy(packet->destination, ip.destination, 16);
    packet->source_port = read16(ip.payload); packet->destination_port = read16(ip.payload + 2);
    packet->payload = ip.payload + 8; packet->length = ip.payload_length - 8;
    return true;
}
