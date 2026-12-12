#include "net_packet.h"

static uint16_t read_be16(const uint8_t *bytes) {
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

static void write_be16(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

uint16_t aether_internet_checksum(const void *data, size_t length) {
    if (data == 0) return 0;
    const uint8_t *bytes = data;
    uint32_t sum = 0;
    while (length >= 2u) {
        sum += read_be16(bytes);
        bytes += 2;
        length -= 2;
    }
    if (length != 0) sum += (uint32_t)bytes[0] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

bool aether_ethernet_parse(const void *frame, size_t frame_length,
                           struct aether_ethernet_frame *frame_out) {
    if (frame == 0 || frame_out == 0 ||
        frame_length < AETHER_ETHERNET_HEADER_SIZE) return false;
    const uint8_t *bytes = frame;
    frame_out->destination = bytes;
    frame_out->source = bytes + 6u;
    frame_out->type = read_be16(bytes + 12u);
    frame_out->payload = bytes + AETHER_ETHERNET_HEADER_SIZE;
    frame_out->payload_length = frame_length - AETHER_ETHERNET_HEADER_SIZE;
    return true;
}

bool aether_ipv4_parse(const struct aether_ethernet_frame *frame,
                       struct aether_ipv4_packet *packet_out) {
    if (frame == 0 || packet_out == 0 || frame->payload == 0 ||
        frame->type != AETHER_ETHERNET_TYPE_IPV4 || frame->payload_length < 20u)
        return false;

    const uint8_t *header = frame->payload;
    uint8_t version = header[0] >> 4;
    uint8_t header_words = header[0] & 0x0fu;
    if (version != 4u || header_words < 5u) return false;
    size_t header_length = (size_t)header_words * 4u;
    if (header_length > frame->payload_length) return false;

    uint16_t total_length = read_be16(header + 2u);
    if (total_length < header_length || total_length > frame->payload_length ||
        aether_internet_checksum(header, header_length) != 0) return false;

    uint16_t fragment = read_be16(header + 6u);
    if ((fragment & 0x8000u) != 0) return false;

    packet_out->identification = read_be16(header + 4u);
    packet_out->dont_fragment = (fragment & 0x4000u) != 0;
    packet_out->more_fragments = (fragment & 0x2000u) != 0;
    packet_out->fragment_offset = (uint16_t)(fragment & 0x1fffu);
    packet_out->ttl = header[8];
    packet_out->protocol = header[9];
    for (uint32_t i = 0; i < 4u; ++i) {
        packet_out->source[i] = header[12u + i];
        packet_out->destination[i] = header[16u + i];
    }
    packet_out->payload = header + header_length;
    packet_out->payload_length = total_length - header_length;
    return true;
}

static bool prepare_test_frame(uint8_t *bytes, size_t length) {
    if (bytes == 0 || length != AETHER_ETHERNET_HEADER_SIZE + 27u) return false;
    for (uint32_t i = 0; i < 12u; ++i) bytes[i] = (uint8_t)(i + 1u);
    write_be16(bytes + 12u, AETHER_ETHERNET_TYPE_IPV4);
    uint8_t *ip = bytes + AETHER_ETHERNET_HEADER_SIZE;
    for (uint32_t i = 0; i < 27u; ++i) ip[i] = 0;
    ip[0] = 0x46u;
    write_be16(ip + 2u, 27u);
    write_be16(ip + 4u, 0x1234u);
    write_be16(ip + 6u, 0x2000u);
    ip[8] = 64u;
    ip[9] = 17u;
    ip[12] = 192u;
    ip[13] = 0u;
    ip[14] = 2u;
    ip[15] = 1u;
    ip[16] = 198u;
    ip[17] = 51u;
    ip[18] = 100u;
    ip[19] = 9u;
    ip[20] = 1u;
    ip[21] = 1u;
    ip[22] = 1u;
    ip[23] = 0u;
    ip[24] = 0xaau;
    ip[25] = 0xbbu;
    ip[26] = 0xccu;
    write_be16(ip + 10u, aether_internet_checksum(ip, 24u));
    return true;
}

static bool prepare_test_ethernet(uint8_t *bytes, size_t length,
                                  struct aether_ethernet_frame *ethernet_out) {
    return prepare_test_frame(bytes, length) &&
           aether_ethernet_parse(bytes, length, ethernet_out);
}

bool aether_net_packet_test(void) {
    uint8_t bytes[AETHER_ETHERNET_HEADER_SIZE + 27u];
    struct aether_ethernet_frame ethernet;
    struct aether_ipv4_packet ipv4;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet) ||
        ethernet.type != AETHER_ETHERNET_TYPE_IPV4 ||
        ethernet.payload_length != 27u || ethernet.destination != bytes ||
        !aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (ipv4.identification != 0x1234u || ipv4.ttl != 64u ||
        ipv4.protocol != 17u || ipv4.fragment_offset != 0u ||
        ipv4.dont_fragment || !ipv4.more_fragments ||
        ipv4.payload_length != 3u || ipv4.payload[0] != 0xaau ||
        ipv4.source[0] != 192u || ipv4.source[1] != 0u ||
        ipv4.source[2] != 2u || ipv4.source[3] != 1u ||
        ipv4.destination[0] != 198u || ipv4.destination[1] != 51u ||
        ipv4.destination[2] != 100u || ipv4.destination[3] != 9u)
        return false;

    if (aether_ethernet_parse(bytes, 13u, &ethernet)) return false;

    bytes[12] = 0x86u;
    bytes[13] = 0xddu;
    if (!aether_ethernet_parse(bytes, sizeof(bytes), &ethernet) ||
        aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;

    uint8_t *ip = bytes + AETHER_ETHERNET_HEADER_SIZE;
    ip[0] = 0x65u;
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    ip[0] = 0x44u;
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    ip[0] = 0x4fu;
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    write_be16(ip + 2u, 23u);
    write_be16(ip + 10u, 0);
    write_be16(ip + 10u, aether_internet_checksum(ip, 24u));
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    write_be16(ip + 2u, 28u);
    write_be16(ip + 10u, 0);
    write_be16(ip + 10u, aether_internet_checksum(ip, 24u));
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    ip[10] ^= 1u;
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;
    if (!prepare_test_ethernet(bytes, sizeof(bytes), &ethernet)) return false;
    write_be16(ip + 6u, 0x8000u);
    write_be16(ip + 10u, 0);
    write_be16(ip + 10u, aether_internet_checksum(ip, 24u));
    if (aether_ipv4_parse(&ethernet, &ipv4)) return false;

    return true;
}
