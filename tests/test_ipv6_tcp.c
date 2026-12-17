#include "ipv6_tcp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 1}, peer[6] = {2, 0, 0, 0, 0, 2};
    uint8_t frame[1514], payload[] = {1, 2, 3, 4, 5};
    struct aether_tcp_segment s = {.source = {0x20, 1, [15] = 1},
        .destination = {0x20, 1, [15] = 2}, .source_port = 40000, .destination_port = 443,
        .sequence = 0xfedcba98, .acknowledgement = 0x12345678, .flags = AETHER_TCP_SYN,
        .window = 2048, .mss = 1220, .payload = payload, .length = sizeof(payload)};
    struct aether_tcp_segment out;
    size_t n = aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame));
    assert(n == 83 && aether_tcp_parse(frame, n, mac, &out));
    assert(out.source_port == 40000 && out.destination_port == 443 && out.mss == 1220 &&
           out.sequence == s.sequence && out.acknowledgement == s.acknowledgement &&
           out.window == 2048 && out.length == 5 && !memcmp(out.payload, payload, 5));
    for (size_t i = 0; i < n; ++i) assert(!aether_tcp_parse(frame, i, mac, &out));
    frame[n - 1] ^= 1;
    assert(!aether_tcp_parse(frame, n, mac, &out));
    frame[n - 1] ^= 1;
    frame[66] = 0x40;
    assert(!aether_tcp_parse(frame, n, mac, &out));
    assert(!aether_tcp_frame(peer, mac, &s, 0, frame, sizeof(frame)));
    s.length = 1441;
    assert(!aether_tcp_frame(peer, mac, &s, 64, frame, sizeof(frame)));
    puts("IPv6 TCP framing, checksum and bounds tests passed");
    return 0;
}
