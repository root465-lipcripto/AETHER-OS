#include "ipv6_tcp.h"
#include "net_packet.h"

static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | get16(p + 2); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)(v >> 16)); put16(p + 2, (uint16_t)v); }
static uint16_t checksum(const uint8_t *src, const uint8_t *dst, const uint8_t *tcp, size_t size) {
    uint32_t sum = (uint32_t)size + 6u;
    for (unsigned i = 0; i < 16; i += 2) sum += get16(src + i) + get16(dst + i);
    for (size_t i = 0; i + 1 < size; i += 2) sum += get16(tcp + i);
    if (size & 1u) sum += (uint32_t)tcp[size - 1] << 8;
    while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
    return (uint16_t)~sum;
}
size_t aether_tcp_frame(const uint8_t mac[6], const uint8_t peer[6],
    const struct aether_tcp_segment *s, uint8_t hop, uint8_t *frame, size_t capacity) {
    if (!mac || !peer || !s || !frame || !hop || !s->source_port || !s->destination_port ||
        (!s->payload && s->length) || s->length > AETHER_TCP_MAX_PAYLOAD ||
        s->sack_count > AETHER_TCP_MAX_SACK ||
        (s->window_scale_present && (!(s->flags & AETHER_TCP_SYN) || s->window_scale > 14)) ||
        (s->sack_permitted && !(s->flags & AETHER_TCP_SYN)) ||
        (s->sack_count && (!(s->flags & AETHER_TCP_ACK) || (s->flags & AETHER_TCP_SYN)))) return 0;
    size_t options = ((s->flags & AETHER_TCP_SYN) && s->mss ? 4u : 0u) +
                     (s->window_scale_present ? 3u : 0u) + (s->sack_permitted ? 2u : 0u) +
                     (s->timestamp_present ? 10u : 0u) +
                     (s->sack_count ? 2u + 8u * s->sack_count : 0u);
    if (options > 40u) return 0;
    size_t header = 20u + ((options + 3u) & ~(size_t)3u);
    size_t size = header + s->length;
    if (size > 1460 || capacity < 54 + size) return 0;
    copy(frame, peer, 6); copy(frame + 6, mac, 6); put16(frame + 12, AETHER_ETHERNET_TYPE_IPV6);
    for (unsigned i = 14; i < 54 + header; ++i) frame[i] = 0;
    frame[14] = (uint8_t)(0x60u | (s->traffic_class >> 4));
    frame[15] = (uint8_t)(s->traffic_class << 4);
    put16(frame + 18, (uint16_t)size); frame[20] = 6; frame[21] = hop;
    copy(frame + 22, s->source, 16); copy(frame + 38, s->destination, 16);
    uint8_t *tcp = frame + 54;
    put16(tcp, s->source_port); put16(tcp + 2, s->destination_port);
    put32(tcp + 4, s->sequence); put32(tcp + 8, s->acknowledgement);
    tcp[12] = (uint8_t)((header / 4) << 4); tcp[13] = s->flags;
    put16(tcp + 14, s->window); put16(tcp + 18, (s->flags & AETHER_TCP_URG) ? s->urgent_pointer : 0);
    size_t at = 20;
    if ((s->flags & AETHER_TCP_SYN) && s->mss) {
        tcp[at++] = 2; tcp[at++] = 4; put16(tcp + at, s->mss); at += 2;
    }
    if (s->window_scale_present) { tcp[at++] = 3; tcp[at++] = 3; tcp[at++] = s->window_scale; }
    if (s->sack_permitted) { tcp[at++] = 4; tcp[at++] = 2; }
    if (s->timestamp_present) {
        tcp[at++] = 8; tcp[at++] = 10;
        put32(tcp + at, s->ts_value); put32(tcp + at + 4, s->ts_echo); at += 8;
    }
    if (s->sack_count) {
        tcp[at++] = 5; tcp[at++] = (uint8_t)(2u + 8u * s->sack_count);
        for (unsigned i = 0; i < s->sack_count; ++i) {
            put32(tcp + at, s->sacks[i].left); put32(tcp + at + 4, s->sacks[i].right); at += 8;
        }
    }
    copy(tcp + header, s->payload, s->length);
    put16(tcp + 16, checksum(s->source, s->destination, tcp, size));
    return 54 + size;
}
bool aether_tcp_parse(const uint8_t *frame, size_t length, const uint8_t mac[6],
    struct aether_tcp_segment *s) {
    struct aether_ethernet_frame eth;
    struct aether_ipv6_packet ip;
    static const uint8_t zero[6] = {0};
    if (!frame || !mac || !s || !aether_ethernet_parse(frame, length, &eth) ||
        !equal(eth.destination, mac, 6) || (eth.source[0] & 1u) || equal(eth.source, zero, 6) ||
        !aether_ipv6_parse(&eth, &ip) || !ip.hop_limit || !ip.upper_layer_available ||
        ip.extension_count || ip.fragmented || ip.next_header != 6 || ip.payload_length < 20 ||
        ip.payload_length > 1460 || checksum(ip.source, ip.destination, ip.payload, ip.payload_length)) return false;
    const uint8_t *tcp = ip.payload;
    size_t header = (size_t)(tcp[12] >> 4) * 4;
    if ((tcp[12] & 15u) || header < 20 || header > ip.payload_length ||
        !get16(tcp) || !get16(tcp + 2)) return false;
    uint16_t mss = 0;
    bool sack_permitted = false, window_scale_present = false, timestamp_present = false;
    uint32_t ts_value = 0, ts_echo = 0;
    uint8_t sack_count = 0, window_scale = 0;
    for (size_t i = 20; i < header;) {
        uint8_t kind = tcp[i++];
        if (!kind) break;
        if (kind == 1) continue;
        if (i >= header) return false;
        unsigned size = tcp[i++];
        if (size < 2 || size - 2 > header - i) return false;
        if (kind == 2) {
            if (size != 4 || !(tcp[13] & AETHER_TCP_SYN) || mss || !(mss = get16(tcp + i))) return false;
        } else if (kind == 3) {
            if (size != 3 || window_scale_present) return false;
            if (tcp[13] & AETHER_TCP_SYN) {
                window_scale_present = true;
                window_scale = tcp[i] > 14 ? 14 : tcp[i];
            }
        } else if (kind == 4) {
            if (size != 2 || !(tcp[13] & AETHER_TCP_SYN) || sack_permitted) return false;
            sack_permitted = true;
        } else if (kind == 8) {
            if (size != 10 || timestamp_present) return false;
            timestamp_present = true;
            ts_value = get32(tcp + i); ts_echo = get32(tcp + i + 4);
        } else if (kind == 5) {
            if (!(tcp[13] & AETHER_TCP_ACK) || (tcp[13] & AETHER_TCP_SYN) || sack_count ||
                size < 10 || (size - 2) % 8 || (size - 2) / 8 > AETHER_TCP_MAX_SACK) return false;
            sack_count = (uint8_t)((size - 2) / 8);
            for (unsigned j = 0; j < sack_count; ++j) {
                s->sacks[j].left = get32(tcp + i + 8 * j);
                s->sacks[j].right = get32(tcp + i + 8 * j + 4);
            }
        }
        i += size - 2;
    }
    copy(s->source, ip.source, 16); copy(s->destination, ip.destination, 16);
    s->source_port = get16(tcp); s->destination_port = get16(tcp + 2);
    s->sequence = get32(tcp + 4); s->acknowledgement = get32(tcp + 8);
    s->flags = tcp[13]; s->traffic_class = ip.traffic_class;
    s->window = get16(tcp + 14); s->urgent_pointer = get16(tcp + 18); s->mss = mss;
    s->sack_permitted = sack_permitted; s->sack_count = sack_count;
    s->window_scale_present = window_scale_present; s->window_scale = window_scale;
    s->timestamp_present = timestamp_present; s->ts_value = ts_value; s->ts_echo = ts_echo;
    s->payload = tcp + header; s->length = ip.payload_length - header;
    return true;
}
