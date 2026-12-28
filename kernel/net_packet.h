#ifndef AETHER_KERNEL_NET_PACKET_H
#define AETHER_KERNEL_NET_PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_ETHERNET_HEADER_SIZE 14u
#define AETHER_ETHERNET_TYPE_IPV4 0x0800u
#define AETHER_ETHERNET_TYPE_ARP 0x0806u
#define AETHER_ETHERNET_TYPE_IPV6 0x86ddu
#define AETHER_IPV6_MAX_EXTENSIONS 8u

struct aether_ethernet_frame {
    const uint8_t *destination;
    const uint8_t *source;
    uint16_t type;
    const uint8_t *payload;
    size_t payload_length;
};

struct aether_ipv4_packet {
    uint8_t source[4];
    uint8_t destination[4];
    uint16_t identification;
    uint16_t fragment_offset;
    uint8_t ttl;
    uint8_t protocol;
    bool dont_fragment;
    bool more_fragments;
    const uint8_t *payload;
    size_t payload_length;
};

struct aether_ipv6_packet {
    uint8_t source[16];
    uint8_t destination[16];
    uint32_t flow_label;
    uint32_t fragment_id;
    uint16_t fragment_offset;
    uint16_t fragment_header_offset;
    uint16_t fragment_previous_next_header_offset;
    uint16_t fragment_payload_offset;
    uint8_t traffic_class;
    uint8_t fragment_next_header;
    uint8_t hop_limit;
    uint8_t next_header;
    uint8_t extension_count;
    bool fragmented;
    bool more_fragments;
    bool upper_layer_available;
    const uint8_t *payload;
    size_t payload_length;
};

bool aether_ethernet_parse(const void *frame, size_t frame_length,
                           struct aether_ethernet_frame *frame_out);
uint16_t aether_internet_checksum(const void *data, size_t length);
bool aether_ipv4_parse(const struct aether_ethernet_frame *frame,
                       struct aether_ipv4_packet *packet_out);
bool aether_net_packet_test(void);
bool aether_ipv6_parse(const struct aether_ethernet_frame *frame,
                       struct aether_ipv6_packet *packet_out);
bool aether_ipv6_packet_test(void);

#endif
