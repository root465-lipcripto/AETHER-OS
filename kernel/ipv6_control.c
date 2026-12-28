#include "ipv6_control.h"
#include "net_packet.h"

static void copy(uint8_t *to, const uint8_t *from, size_t count) {
    for (size_t i = 0; i < count; ++i) to[i] = from[i];
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t count) {
    for (size_t i = 0; i < count; ++i) if (a[i] != b[i]) return false;
    return true;
}

static bool zero(const uint8_t *p, size_t count) {
    for (size_t i = 0; i < count; ++i) if (p[i]) return false;
    return true;
}

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static uint16_t get16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

bool aether_ipv6_packet_too_big_parse(const uint8_t *frame, size_t length,
                                      const uint8_t mac[6], const uint8_t local[16],
                                      struct aether_ipv6_packet_too_big *result) {
    struct aether_ethernet_frame ethernet;
    struct aether_ipv6_packet ip;
    if (!frame || !mac || !local || !result ||
        !aether_ethernet_parse(frame, length, &ethernet) ||
        !equal(ethernet.destination, mac, 6) || (ethernet.source[0] & 1u) ||
        zero(ethernet.source, 6) || !aether_ipv6_parse(&ethernet, &ip) ||
        ip.extension_count || !ip.upper_layer_available || ip.next_header != 58 ||
        ip.payload_length < 56 || ip.source[0] == 0xff || zero(ip.source, 16) ||
        !equal(ip.destination, local, 16) ||
        aether_icmpv6_checksum(ip.source, ip.destination, ip.payload, ip.payload_length))
        return false;
    const uint8_t *message = ip.payload;
    if (message[0] != 2 || message[1] != 0) return false;
    const uint8_t *quoted = message + 8;
    if ((quoted[0] >> 4) != 6 || quoted[6] != 6 || get16(quoted + 4) < 8 ||
        zero(quoted + 8, 16) || zero(quoted + 24, 16) ||
        quoted[8] == 0xff || quoted[24] == 0xff ||
        !equal(quoted + 8, ip.destination, 16)) return false;
    uint32_t reported_mtu = get32(message + 4);
    uint32_t effective_mtu = reported_mtu < 1280u ? 1280u : reported_mtu;
    uint32_t quoted_size = 40u + get16(quoted + 4);
    if (quoted_size <= effective_mtu) return false;
    struct aether_ipv6_packet_too_big parsed = {0};
    copy(parsed.quoted_source, quoted + 8, 16);
    copy(parsed.quoted_destination, quoted + 24, 16);
    parsed.mtu = effective_mtu;
    parsed.source_port = get16(quoted + 40);
    parsed.destination_port = get16(quoted + 42);
    parsed.tcp_sequence = get32(quoted + 44);
    *result = parsed;
    return true;
}

void aether_ipv6_link_local(const uint8_t mac[6], uint8_t address[16]) {
    for (size_t i = 0; i < 16; ++i) address[i] = 0;
    address[0] = 0xfe;
    address[1] = 0x80;
    address[8] = mac[0] ^ 2u;
    address[9] = mac[1];
    address[10] = mac[2];
    address[11] = 0xff;
    address[12] = 0xfe;
    for (size_t i = 0; i < 3; ++i) address[13 + i] = mac[3 + i];
}

uint16_t aether_icmpv6_checksum(const uint8_t source[16], const uint8_t destination[16],
                                const uint8_t *message, size_t length) {
    if (!source || !destination || !message || length > 65535u) return 0xffffu;
    uint32_t sum = (uint32_t)length + 58u;
    for (size_t i = 0; i < 16; i += 2) {
        sum += ((uint32_t)source[i] << 8) | source[i + 1];
        sum += ((uint32_t)destination[i] << 8) | destination[i + 1];
    }
    size_t i = 0;
    for (; i + 1 < length; i += 2)
        sum += ((uint32_t)message[i] << 8) | message[i + 1];
    if (i < length) sum += (uint32_t)message[i] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}

size_t aether_ipv6_dad_probe(const uint8_t mac[6], const uint8_t address[16],
                             uint8_t *frame, size_t capacity) {
    if (!mac || !address || !frame || capacity < 78) return 0;
    uint8_t destination[16] = {0xff, 2};
    destination[11] = 1; destination[12] = 0xff;
    copy(destination + 13, address + 13, 3);
    for (size_t i = 0; i < 78; ++i) frame[i] = 0;
    frame[0] = 0x33; frame[1] = 0x33; frame[2] = 0xff;
    copy(frame + 3, address + 13, 3);
    copy(frame + 6, mac, 6);
    put16(frame + 12, AETHER_ETHERNET_TYPE_IPV6);
    frame[14] = 0x60; put16(frame + 18, 24);
    frame[20] = 58; frame[21] = 255;
    copy(frame + 38, destination, 16);
    frame[54] = 135;
    copy(frame + 62, address, 16);
    put16(frame + 56, aether_icmpv6_checksum(frame + 22, destination, frame + 54, 24));
    return 78;
}

bool aether_ipv6_dad_conflict(const uint8_t *frame, size_t length,
                              const uint8_t mac[6], const uint8_t address[16]) {
    struct aether_ethernet_frame ethernet;
    struct aether_ipv6_packet ip;
    if (!frame || !mac || !address || !aether_ethernet_parse(frame, length, &ethernet) ||
        !aether_ipv6_parse(&ethernet, &ip) || ip.extension_count || !ip.upper_layer_available ||
        ip.next_header != 58 || ip.hop_limit != 255 || ip.payload_length < 24 ||
        (ethernet.source[0] & 1u) || zero(ethernet.source, 6) || equal(ethernet.source, mac, 6) ||
        ip.source[0] == 0xff || ip.payload[1] || !equal(ip.payload + 8, address, 16) ||
        aether_icmpv6_checksum(ip.source, ip.destination, ip.payload, ip.payload_length)) return false;
    bool unspecified = zero(ip.source, 16);
    if (ip.payload[0] == 135) {
        uint8_t solicited[16] = {0xff, 2};
        solicited[11] = 1; solicited[12] = 0xff;
        copy(solicited + 13, address + 13, 3);
        if (!unspecified || !equal(ip.destination, solicited, 16)) return false;
    } else if (ip.payload[0] == 136) {
        if (unspecified || (!equal(ip.destination, address, 16) &&
            !(ip.destination[0] == 0xff && ip.destination[1] == 2 &&
              zero(ip.destination + 2, 13) && ip.destination[15] == 1))) return false;
        if (ip.destination[0] == 0xff && (ip.payload[4] & 0x40u)) return false;
    } else return false;
    for (size_t offset = 24; offset < ip.payload_length;) {
        if (ip.payload_length - offset < 2 || !ip.payload[offset + 1]) return false;
        size_t size = (size_t)ip.payload[offset + 1] * 8u;
        if (size > ip.payload_length - offset ||
            (unspecified && ip.payload[offset] == 1)) return false;
        offset += size;
    }
    return true;
}

bool aether_ipv6_control_reply(const uint8_t *frame, size_t length,
                               const uint8_t mac[6], const uint8_t address[16],
                               uint8_t *reply, size_t capacity, size_t *reply_length) {
    struct aether_ethernet_frame ethernet;
    struct aether_ipv6_packet ip;
    if (!frame || !mac || !address || !reply || !reply_length ||
        !aether_ethernet_parse(frame, length, &ethernet) ||
        !aether_ipv6_parse(&ethernet, &ip) || ip.extension_count != 0 ||
        !ip.upper_layer_available || ip.next_header != 58 || ip.payload_length < 8 ||
        ip.source[0] == 0xff || (ethernet.source[0] & 1u) || zero(ethernet.source, 6) ||
        aether_icmpv6_checksum(ip.source, ip.destination, ip.payload, ip.payload_length) != 0)
        return false;
    const uint8_t *message = ip.payload;
    if (message[1] != 0) return false;
    uint8_t destination[16];
    uint8_t destination_mac[6];
    size_t message_length;
    bool solicitation = message[0] == 135;
    bool unspecified = zero(ip.source, 16);
    if (message[0] == 128) {
        if (unspecified || !equal(ip.destination, address, 16) ||
            !equal(ethernet.destination, mac, 6)) return false;
        copy(destination, ip.source, 16);
        copy(destination_mac, ethernet.source, 6);
        message_length = ip.payload_length;
    } else if (solicitation) {
        if (ip.hop_limit != 255 || ip.payload_length < 24 ||
            !equal(message + 8, address, 16)) return false;
        uint8_t solicited[16] = {0};
        solicited[0] = 0xff; solicited[1] = 2;
        solicited[11] = 1; solicited[12] = 0xff;
        copy(solicited + 13, address + 13, 3);
        uint8_t multicast_mac[6] = {0x33, 0x33, 0xff, address[13], address[14], address[15]};
        bool multicast = equal(ip.destination, solicited, 16);
        if (multicast ? !equal(ethernet.destination, multicast_mac, 6) :
            (!equal(ip.destination, address, 16) || !equal(ethernet.destination, mac, 6)))
            return false;
        if (unspecified && !multicast) return false;
        bool source_option = false;
        for (size_t offset = 24; offset < ip.payload_length;) {
            if (ip.payload_length - offset < 2 || message[offset + 1] == 0) return false;
            size_t option_length = (size_t)message[offset + 1] * 8u;
            if (option_length > ip.payload_length - offset) return false;
            if (message[offset] == 1) {
                if (unspecified || source_option || option_length != 8 ||
                    !equal(message + offset + 2, ethernet.source, 6)) return false;
                source_option = true;
            }
            offset += option_length;
        }
        if (unspecified) {
            for (size_t i = 0; i < 16; ++i) destination[i] = 0;
            destination[0] = 0xff; destination[1] = 2; destination[15] = 1;
            destination_mac[0] = 0x33; destination_mac[1] = 0x33;
            destination_mac[2] = 0; destination_mac[3] = 0;
            destination_mac[4] = 0; destination_mac[5] = 1;
        } else {
            copy(destination, ip.source, 16);
            copy(destination_mac, ethernet.source, 6);
        }
        message_length = 32;
    } else return false;

    if (message_length > 1460u || capacity < 54u + message_length) return false;
    copy(reply, destination_mac, 6);
    copy(reply + 6, mac, 6);
    put16(reply + 12, AETHER_ETHERNET_TYPE_IPV6);
    for (size_t i = 14; i < 54; ++i) reply[i] = 0;
    reply[14] = 0x60;
    put16(reply + 18, (uint16_t)message_length);
    reply[20] = 58;
    reply[21] = solicitation ? 255 : 64;
    copy(reply + 22, address, 16);
    copy(reply + 38, destination, 16);
    uint8_t *out = reply + 54;
    if (solicitation) {
        for (size_t i = 0; i < message_length; ++i) out[i] = 0;
        out[0] = 136;
        out[4] = unspecified ? 0x20 : 0x60;
        copy(out + 8, address, 16);
        out[24] = 2; out[25] = 1;
        copy(out + 26, mac, 6);
    } else {
        copy(out, message, message_length);
        out[0] = 129;
        out[2] = out[3] = 0;
    }
    put16(out + 2, aether_icmpv6_checksum(address, destination, out, message_length));
    *reply_length = 54u + message_length;
    return true;
}
