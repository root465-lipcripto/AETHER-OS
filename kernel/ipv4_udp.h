#ifndef AETHER_IPV4_UDP_H
#define AETHER_IPV4_UDP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct aether_ipv4_udp_packet {
    uint8_t source[4];
    uint8_t destination[4];
    uint16_t source_port;
    uint16_t destination_port;
    const uint8_t *payload;
    size_t length;
};

size_t aether_ipv4_udp_frame(const uint8_t mac[6], const uint8_t peer_mac[6],
                             const uint8_t source[4], const uint8_t destination[4],
                             uint16_t source_port, uint16_t destination_port,
                             uint8_t ttl, const uint8_t *payload, size_t length,
                             uint8_t *frame, size_t capacity);
bool aether_ipv4_udp_parse(const uint8_t *frame, size_t length,
                           const uint8_t mac[6],
                           struct aether_ipv4_udp_packet *packet);

#endif
