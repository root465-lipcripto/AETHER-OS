#ifndef AETHER_IPV6_CONTROL_H
#define AETHER_IPV6_CONTROL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void aether_ipv6_link_local(const uint8_t mac[6], uint8_t address[16]);
uint16_t aether_icmpv6_checksum(const uint8_t source[16], const uint8_t destination[16],
                                const uint8_t *message, size_t length);
struct aether_ipv6_packet_too_big {
    uint8_t quoted_source[16], quoted_destination[16];
    uint32_t mtu, tcp_sequence;
    uint16_t source_port, destination_port;
};
/* Parse a checksummed ICMPv6 Packet Too Big addressed to this local address.
   The quote must identify an IPv6/TCP packet and include its first 8 bytes. */
bool aether_ipv6_packet_too_big_parse(const uint8_t *frame, size_t length,
                                      const uint8_t mac[6], const uint8_t local[16],
                                      struct aether_ipv6_packet_too_big *result);
/* Build a DAD solicitation and recognize a valid conflicting NS or NA. */
size_t aether_ipv6_dad_probe(const uint8_t mac[6], const uint8_t address[16],
                             uint8_t *frame, size_t capacity);
bool aether_ipv6_dad_conflict(const uint8_t *frame, size_t length,
                              const uint8_t mac[6], const uint8_t address[16]);
/* Builds a reply in a separate buffer. Returns false for unsupported or invalid frames. */
bool aether_ipv6_control_reply(const uint8_t *frame, size_t length,
                               const uint8_t mac[6], const uint8_t address[16],
                               uint8_t *reply, size_t capacity, size_t *reply_length);

#endif
