#include "ipv4_udp.h"
#include "net_packet.h"

#define IPV4_HEADER_SIZE 20u
#define UDP_HEADER_SIZE 8u
#define IPV4_UDP_MAX_PAYLOAD 1472u

static void copy(uint8_t *destination, const uint8_t *source, size_t length) {
    for (size_t i = 0; i < length; ++i) destination[i] = source[i];
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t length) {
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return false;
    return true;
}

static uint16_t read16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static void write16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t udp_checksum(const uint8_t source[4], const uint8_t destination[4],
                             const uint8_t *udp, size_t length) {
    uint32_t sum = 17u + (uint32_t)length;
    for (unsigned i = 0; i < 4; i += 2) {
        sum += read16(source + i);
        sum += read16(destination + i);
    }
    for (size_t i = 0; i + 1 < length; i += 2) sum += read16(udp + i);
    if (length & 1u) sum += (uint32_t)udp[length - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

size_t aether_ipv4_udp_frame(const uint8_t mac[6], const uint8_t peer_mac[6],
                             const uint8_t source[4], const uint8_t destination[4],
                             uint16_t source_port, uint16_t destination_port,
                             uint8_t ttl, const uint8_t *payload, size_t length,
                             uint8_t *frame, size_t capacity) {
    size_t total = IPV4_HEADER_SIZE + UDP_HEADER_SIZE + length;
    size_t frame_size = AETHER_ETHERNET_HEADER_SIZE + total;
    if (!mac || !peer_mac || !source || !destination || !frame ||
        (!payload && length) || !source_port || !destination_port || !ttl ||
        length > IPV4_UDP_MAX_PAYLOAD || capacity < frame_size) return 0;

    copy(frame, peer_mac, 6);
    copy(frame + 6, mac, 6);
    write16(frame + 12, AETHER_ETHERNET_TYPE_IPV4);
    uint8_t *ip = frame + AETHER_ETHERNET_HEADER_SIZE;
    for (size_t i = 0; i < IPV4_HEADER_SIZE + UDP_HEADER_SIZE; ++i) ip[i] = 0;
    ip[0] = 0x45;
    write16(ip + 2, (uint16_t)total);
    write16(ip + 4, 1);
    write16(ip + 6, 0x4000);
    ip[8] = ttl;
    ip[9] = 17;
    copy(ip + 12, source, 4);
    copy(ip + 16, destination, 4);
    write16(ip + 10, aether_internet_checksum(ip, IPV4_HEADER_SIZE));

    uint8_t *udp = ip + IPV4_HEADER_SIZE;
    write16(udp, source_port);
    write16(udp + 2, destination_port);
    write16(udp + 4, (uint16_t)(UDP_HEADER_SIZE + length));
    if (length) copy(udp + UDP_HEADER_SIZE, payload, length);
    uint16_t checksum = udp_checksum(source, destination, udp, UDP_HEADER_SIZE + length);
    write16(udp + 6, checksum ? checksum : 0xffffu);
    return frame_size;
}

bool aether_ipv4_udp_parse(const uint8_t *frame, size_t length,
                           const uint8_t mac[6],
                           struct aether_ipv4_udp_packet *packet) {
    struct aether_ethernet_frame ethernet;
    struct aether_ipv4_packet ip;
    static const uint8_t zero_mac[6] = {0};
    if (!frame || !mac || !packet || !aether_ethernet_parse(frame, length, &ethernet) ||
        !equal(ethernet.destination, mac, 6) || (ethernet.source[0] & 1u) ||
        equal(ethernet.source, zero_mac, 6) || !aether_ipv4_parse(&ethernet, &ip) ||
        ip.ttl == 0 || ip.protocol != 17 || ip.fragment_offset || ip.more_fragments ||
        ip.payload_length < UDP_HEADER_SIZE || ip.payload_length > 1480u) return false;

    uint16_t udp_length = read16(ip.payload + 4);
    uint16_t source_port = read16(ip.payload);
    uint16_t destination_port = read16(ip.payload + 2);
    uint16_t checksum = read16(ip.payload + 6);
    if (!source_port || !destination_port || udp_length < UDP_HEADER_SIZE ||
        udp_length != ip.payload_length ||
        (checksum && udp_checksum(ip.source, ip.destination, ip.payload, udp_length) != 0))
        return false;

    copy(packet->source, ip.source, 4);
    copy(packet->destination, ip.destination, 4);
    packet->source_port = source_port;
    packet->destination_port = destination_port;
    packet->payload = ip.payload + UDP_HEADER_SIZE;
    packet->length = udp_length - UDP_HEADER_SIZE;
    return true;
}
