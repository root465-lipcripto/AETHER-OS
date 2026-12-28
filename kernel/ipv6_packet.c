#include "net_packet.h"

static uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static bool options_valid(const uint8_t *p, size_t length) {
    size_t offset = 2;
    while (offset < length) {
        if (p[offset] == 0) {
            ++offset;
        } else {
            if (length - offset < 2u || p[offset + 1u] > length - offset - 2u)
                return false;
            offset += 2u + p[offset + 1u];
        }
    }
    return true;
}

bool aether_ipv6_parse(const struct aether_ethernet_frame *frame,
                       struct aether_ipv6_packet *out) {
    if (!frame || !out || !frame->payload ||
        frame->type != AETHER_ETHERNET_TYPE_IPV6 || frame->payload_length < 40u)
        return false;
    const uint8_t *ip = frame->payload;
    if ((ip[0] >> 4) != 6u) return false;
    size_t remaining = be16(ip + 4);
    if (remaining > frame->payload_length - 40u) return false;
    uint8_t next = ip[6];
    /* Jumbo payloads are not supported. A zero-length packet can still have
       Ethernet padding, which is outside the IPv6 payload. */
    if (remaining == 0 && next == 0) return false;

    out->traffic_class = (uint8_t)((ip[0] << 4) | (ip[1] >> 4));
    out->flow_label = ((uint32_t)(ip[1] & 15u) << 16) | be16(ip + 2);
    out->hop_limit = ip[7];
    out->fragment_id = 0;
    out->fragment_offset = 0;
    out->fragment_header_offset = 0;
    out->fragment_previous_next_header_offset = 0;
    out->fragment_payload_offset = 0;
    out->fragment_next_header = 0;
    out->fragmented = false;
    out->more_fragments = false;
    out->extension_count = 0;
    for (uint32_t i = 0; i < 16u; ++i) {
        out->source[i] = ip[8u + i];
        out->destination[i] = ip[24u + i];
    }
    const uint8_t *p = ip + 40;
    bool noninitial = false;
    bool routing_required = false;
    uint16_t previous_next_header_offset = 6;
    while (next == 0u || next == 43u || next == 44u || next == 60u) {
        if (out->extension_count >= AETHER_IPV6_MAX_EXTENSIONS || remaining < 8u ||
            (next == 0u && out->extension_count != 0)) return false;
        size_t length;
        if (next == 44u) {
            if (out->fragmented) return false;
            length = 8u;
            uint16_t bits = be16(p + 2);
            if (bits & 6u) return false;
            out->fragmented = true;
            out->fragment_offset = (uint16_t)(bits >> 3);
            out->more_fragments = (bits & 1u) != 0;
            out->fragment_id = ((uint32_t)be16(p + 4) << 16) | be16(p + 6);
            out->fragment_header_offset = (uint16_t)(p - ip);
            out->fragment_previous_next_header_offset = previous_next_header_offset;
            out->fragment_payload_offset = (uint16_t)(p - ip + length);
            out->fragment_next_header = p[0];
            if (out->more_fragments && ((remaining - 8u) & 7u) != 0) return false;
            size_t preceding = (size_t)(p - (ip + 40));
            if (preceding + (size_t)out->fragment_offset * 8u + remaining - 8u >
                65535u) return false;
            noninitial = out->fragment_offset != 0;
        } else {
            length = ((size_t)p[1] + 1u) * 8u;
            if (length > remaining) return false;
            if ((next == 0u || next == 60u) && !options_valid(p, length)) return false;
            if (next == 43u && p[3] != 0) routing_required = true;
        }
        previous_next_header_offset = (uint16_t)(p - ip);
        next = p[0];
        p += length;
        remaining -= length;
        ++out->extension_count;
        if (noninitial) break;
    }
    out->next_header = next;
    out->upper_layer_available = !noninitial && !out->more_fragments &&
        !routing_required && next != 59u && next != 50u && next != 51u;
    out->payload = p;
    out->payload_length = next == 59u && !noninitial ? 0 : remaining;
    return true;
}

bool aether_ipv6_packet_test(void) {
    uint8_t bytes[40u + 8u + 8u + 8u] = {0};
    struct aether_ethernet_frame frame = {0};
    struct aether_ipv6_packet packet;
    frame.type = AETHER_ETHERNET_TYPE_IPV6;
    frame.payload = bytes;
    frame.payload_length = sizeof(bytes);
    bytes[0] = 0x6a; bytes[1] = 0xbc; bytes[2] = 0x12; bytes[3] = 0x34;
    bytes[5] = 24; bytes[6] = 0; bytes[7] = 64;
    bytes[8] = 0x20; bytes[24] = 0xff;
    bytes[40] = 44;
    bytes[48] = 17; bytes[51] = 1; bytes[55] = 7;
    if (!aether_ipv6_parse(&frame, &packet) || packet.traffic_class != 0xab ||
        packet.flow_label != 0xc1234 || packet.hop_limit != 64 ||
        packet.source[0] != 0x20 || packet.destination[0] != 0xff ||
        packet.extension_count != 2 || !packet.fragmented || !packet.more_fragments ||
        packet.fragment_id != 7 || packet.fragment_offset != 0 ||
        packet.next_header != 17 || packet.upper_layer_available ||
        packet.payload_length != 8 || packet.payload != bytes + 56) return false;
    bytes[51] = 9;
    if (!aether_ipv6_parse(&frame, &packet) || packet.upper_layer_available ||
        packet.fragment_offset != 1) return false;
    bytes[5] = 23;
    if (aether_ipv6_parse(&frame, &packet)) return false;
    bytes[5] = 24; bytes[41] = 3;
    if (aether_ipv6_parse(&frame, &packet)) return false;
    bytes[41] = 0; bytes[42] = 1; bytes[43] = 9;
    if (aether_ipv6_parse(&frame, &packet)) return false;
    return true;
}
