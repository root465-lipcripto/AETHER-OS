#ifndef AETHER_IPV6_CONTROL_H
#define AETHER_IPV6_CONTROL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void aether_ipv6_link_local(const uint8_t mac[6], uint8_t address[16]);
uint16_t aether_icmpv6_checksum(const uint8_t source[16], const uint8_t destination[16],
                                const uint8_t *message, size_t length);
/* Builds a reply in a separate buffer. Returns false for unsupported or invalid frames. */
bool aether_ipv6_control_reply(const uint8_t *frame, size_t length,
                               const uint8_t mac[6], const uint8_t address[16],
                               uint8_t *reply, size_t capacity, size_t *reply_length);

#endif
