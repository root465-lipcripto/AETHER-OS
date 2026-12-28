#ifndef AETHER_IPV4_ARP_H
#define AETHER_IPV4_ARP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum aether_arp_operation {
    AETHER_ARP_REQUEST = 1,
    AETHER_ARP_REPLY = 2
};

struct aether_arp_packet {
    uint16_t operation;
    uint8_t sender_mac[6];
    uint8_t sender_ipv4[4];
    uint8_t target_mac[6];
    uint8_t target_ipv4[4];
};

bool aether_arp_parse(const uint8_t *frame, size_t length,
                      struct aether_arp_packet *packet);
size_t aether_arp_request(const uint8_t mac[6], const uint8_t sender_ipv4[4],
                          const uint8_t target_ipv4[4], uint8_t *frame,
                          size_t capacity);
size_t aether_arp_reply(const uint8_t mac[6], const uint8_t sender_ipv4[4],
                        const uint8_t target_mac[6], const uint8_t target_ipv4[4],
                        uint8_t *frame, size_t capacity);

#endif
