#include "ipv6_udp.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "UDP test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 1}, peer[6] = {2, 0, 0, 0, 0, 2};
    const uint8_t src[16] = {0x20, 1, [15] = 1}, dst[16] = {0x20, 1, [15] = 2};
    const uint8_t data[] = {1, 2, 3, 4, 5};
    uint8_t frame[1514];
    struct aether_udp_packet packet;
    CHECK(!aether_udp_frame(mac, peer, src, dst, 123, 456, 64, data, 5, frame, 66));
    CHECK(!aether_udp_frame(mac, peer, src, dst, 0, 456, 64, data, 5, frame, sizeof(frame)));
    size_t n = aether_udp_frame(mac, peer, src, dst, 123, 456, 64, data, 5, frame, sizeof(frame));
    CHECK(n == 67 && aether_udp_parse(frame, n, peer, &packet));
    CHECK(packet.source_port == 123 && packet.destination_port == 456 && packet.length == 5 &&
          !memcmp(packet.payload, data, 5) && !memcmp(packet.source, src, 16));
    frame[66] ^= 1;
    CHECK(!aether_udp_parse(frame, n, peer, &packet));
    frame[66] ^= 1;
    CHECK(!aether_udp_parse(frame, n - 1, peer, &packet));
    CHECK(!aether_udp_parse(frame, n, mac, &packet));
    frame[60] = frame[61] = 0;
    CHECK(!aether_udp_parse(frame, n, peer, &packet));
    puts("IPv6 UDP checksum and framing tests passed");
    return 0;
}
