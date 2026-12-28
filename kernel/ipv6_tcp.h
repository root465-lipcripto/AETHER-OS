#ifndef AETHER_IPV6_TCP_H
#define AETHER_IPV6_TCP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_TCP_FIN 0x01u
#define AETHER_TCP_SYN 0x02u
#define AETHER_TCP_RST 0x04u
#define AETHER_TCP_PSH 0x08u
#define AETHER_TCP_ACK 0x10u
#define AETHER_TCP_URG 0x20u
#define AETHER_TCP_ECE 0x40u
#define AETHER_TCP_CWR 0x80u
#define AETHER_TCP_MAX_PAYLOAD 1440u
#define AETHER_TCP_IPV6_MSS 1220u
#define AETHER_TCP_IPV6_MAX_MSS AETHER_TCP_MAX_PAYLOAD
#define AETHER_TCP_MAX_SACK 4u

struct aether_tcp_sack { uint32_t left, right; };

struct aether_tcp_segment {
    uint8_t source[16], destination[16];
    uint16_t source_port, destination_port, window, mss, urgent_pointer;
    uint32_t sequence, acknowledgement;
    uint8_t flags, traffic_class;
    bool sack_permitted, window_scale_present, timestamp_present;
    uint8_t sack_count, window_scale;
    uint32_t ts_value, ts_echo;
    struct aether_tcp_sack sacks[AETHER_TCP_MAX_SACK];
    const uint8_t *payload;
    size_t length;
};
/* MSS, window scale and SACK-permitted are emitted on SYN. SACK blocks are emitted on ACK.
   Timestamps can be included on any segment.
   The returned frame excludes Ethernet FCS. */
size_t aether_tcp_frame(const uint8_t mac[6], const uint8_t peer_mac[6],
    const struct aether_tcp_segment *segment, uint8_t hop_limit, uint8_t *frame, size_t capacity);
bool aether_tcp_parse(const uint8_t *frame, size_t length, const uint8_t mac[6],
    struct aether_tcp_segment *segment);
#endif
