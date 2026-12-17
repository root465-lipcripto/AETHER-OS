#ifndef AETHER_IPV6_UDP_H
#define AETHER_IPV6_UDP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define AETHER_UDP_IPC_PAYLOAD_MAX 40u
struct aether_udp_packet {
    uint8_t source[16], destination[16];
    uint16_t source_port, destination_port;
    const uint8_t *payload;
    size_t length;
};
size_t aether_udp_frame(const uint8_t mac[6], const uint8_t peer_mac[6],
                         const uint8_t source[16], const uint8_t destination[16],
                         uint16_t source_port, uint16_t destination_port, uint8_t hop_limit,
                         const uint8_t *payload, size_t length, uint8_t *frame, size_t capacity);
bool aether_udp_parse(const uint8_t *frame, size_t length, const uint8_t mac[6],
                        struct aether_udp_packet *packet);
#endif
