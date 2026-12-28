#include "ipv6_tcp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Recalculate the IPv6 pseudo-header checksum after changing TCP options. */
static void seal(uint8_t *frame, size_t size) {
    uint8_t *tcp = frame + 54;
    size_t length = size - 54;
    tcp[16] = tcp[17] = 0;
    uint32_t sum = (uint32_t)length + 6;
    for (unsigned i = 22; i < 54; i += 2) sum += (uint32_t)frame[i] * 256 + frame[i + 1];
    for (size_t i = 0; i < length; i += 2)
        sum += (uint32_t)tcp[i] * 256 + (i + 1 < length ? tcp[i + 1] : 0);
    while (sum >> 16) sum = (sum & 65535u) + (sum >> 16);
    sum = (~sum) & 65535u;
    tcp[16] = (uint8_t)(sum >> 8); tcp[17] = (uint8_t)sum;
}
int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 1}, peer[6] = {2, 0, 0, 0, 0, 2};
    uint8_t frame[1514], payload[] = {1, 2, 3, 4, 5};
    struct aether_tcp_segment s = {.source = {0x20, 1, [15] = 1},
        .destination = {0x20, 1, [15] = 2}, .source_port = 40000, .destination_port = 443,
        .sequence = 0xfedcba98, .acknowledgement = 0x12345678,
        .flags = AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR, .traffic_class = 0x2a,
        .window = 2048, .mss = 1220, .payload = payload, .length = sizeof(payload)};
    struct aether_tcp_segment out;
    size_t n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n == 83 && aether_tcp_parse(frame, n, mac, &out));
    assert(out.source_port == 40000 && out.destination_port == 443 && out.mss == 1220 &&
           out.sequence == s.sequence && out.acknowledgement == s.acknowledgement &&
           out.window == 2048 && out.flags == s.flags && out.traffic_class == 0x2a &&
           out.length == 5 && !memcmp(out.payload, payload, 5));
    for (size_t i = 0; i < n; ++i) assert(!aether_tcp_parse(frame, i, mac, &out));
    frame[n - 1] ^= 1;
    assert(!aether_tcp_parse(frame, n, mac, &out));
    frame[n - 1] ^= 1;
    frame[66] = 0x40;
    assert(!aether_tcp_parse(frame, n, mac, &out));
    assert(!aether_tcp_frame(peer, mac, &s, 0, frame, sizeof(frame)));
    s.length = 1441;
    assert(!aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame)));
    s.length = 0; s.sack_permitted = true; s.window_scale_present = true; s.window_scale = 7;
    n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n && aether_tcp_parse(frame, n, mac, &out) && out.sack_permitted && !out.sack_count &&
           out.window_scale_present && out.window_scale == 7);
    frame[80] = 255; seal(frame, n);
    assert(aether_tcp_parse(frame, n, mac, &out) && out.window_scale == 14);
    frame[79] = 2; seal(frame, n);
    assert(!aether_tcp_parse(frame, n, mac, &out));
    s.flags = AETHER_TCP_ACK; s.sack_permitted = false; s.window_scale_present = false; s.sack_count = 4;
    for (unsigned i = 0; i < 4; ++i)
        s.sacks[i] = (struct aether_tcp_sack){UINT32_MAX - 10 + i * 4, UINT32_MAX - 6 + i * 4};
    n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n && aether_tcp_parse(frame, n, mac, &out) && out.sack_count == 4);
    for (unsigned i = 0; i < 4; ++i)
        assert(out.sacks[i].left == s.sacks[i].left && out.sacks[i].right == s.sacks[i].right);
    frame[75] = 9; seal(frame, n);
    assert(!aether_tcp_parse(frame, n, mac, &out));
    s.timestamp_present = true; s.ts_value = 0xfedcba98; s.ts_echo = 0x12345678;
    assert(!aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame)));
    s.sack_count = 3;
    n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n && aether_tcp_parse(frame, n, mac, &out) && out.timestamp_present &&
           out.ts_value == s.ts_value && out.ts_echo == s.ts_echo && out.sack_count == 3);
    frame[75] = 9; seal(frame, n);
    assert(!aether_tcp_parse(frame, n, mac, &out));
    s.timestamp_present = false;
    s.sack_count = 5;
    assert(!aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame)));
    s.sack_count = 1; s.flags = AETHER_TCP_ACK | AETHER_TCP_URG; s.urgent_pointer = 3;
    n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n && aether_tcp_parse(frame, n, mac, &out) && out.urgent_pointer == 3);
    s.flags = AETHER_TCP_SYN;
    assert(!aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame)));
    puts("IPv6 TCP framing, checksum and bounds tests passed");
    return 0;
}
