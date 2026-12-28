#include "ipv4_udp.h"
#include "net_packet.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(void) {
    const uint8_t mac[6] = {0x52, 0x54, 0, 0x12, 0x34, 0x56};
    const uint8_t peer[6] = {0x52, 0x54, 0, 0x65, 0x43, 0x21};
    const uint8_t source[4] = {192, 0, 2, 10};
    const uint8_t destination[4] = {198, 51, 100, 20};
    const uint8_t payload[] = {0x41, 0x45, 0x54, 0x48, 0x45, 0x52, 0x00};
    uint8_t frame[1514];
    struct aether_ipv4_udp_packet packet;

    CHECK(aether_ipv4_udp_frame(mac, peer, source, destination, 42000, 9000,
                                64, payload, sizeof(payload), frame, 48) == 0);
    size_t size = aether_ipv4_udp_frame(mac, peer, source, destination, 42000, 9000,
                                        64, payload, sizeof(payload), frame, sizeof(frame));
    CHECK(size == 49 && aether_ipv4_udp_parse(frame, size, peer, &packet));
    CHECK(packet.source_port == 42000 && packet.destination_port == 9000);
    CHECK(packet.length == sizeof(payload));
    for (unsigned i = 0; i < 4; ++i)
        CHECK(packet.source[i] == source[i] && packet.destination[i] == destination[i]);
    for (unsigned i = 0; i < sizeof(payload); ++i) CHECK(packet.payload[i] == payload[i]);
    CHECK(!aether_ipv4_udp_parse(frame, size, mac, &packet));
    CHECK(!aether_ipv4_udp_parse(frame, size - 1, peer, &packet));

    uint8_t saved = frame[14 + 8];
    frame[14 + 8] = 0;
    CHECK(!aether_ipv4_udp_parse(frame, size, peer, &packet));
    frame[14 + 8] = saved;
    frame[14 + 20 + 6] ^= 1;
    CHECK(!aether_ipv4_udp_parse(frame, size, peer, &packet));
    frame[14 + 20 + 6] ^= 1;

    /* IPv4 permits a zero UDP checksum. */
    frame[14 + 20 + 6] = frame[14 + 20 + 7] = 0;
    CHECK(aether_ipv4_udp_parse(frame, size, peer, &packet));
    frame[14 + 20 + 5] = 7;
    CHECK(!aether_ipv4_udp_parse(frame, size, peer, &packet));
    frame[14 + 20 + 5] = 15;
    CHECK(aether_ipv4_udp_parse(frame, size, peer, &packet));
    frame[14 + 20 + 5] = 14;
    CHECK(!aether_ipv4_udp_parse(frame, size, peer, &packet));

    size = aether_ipv4_udp_frame(mac, peer, source, destination, 1, 2, 1,
                                 NULL, 0, frame, sizeof(frame));
    CHECK(size == 42 && aether_ipv4_udp_parse(frame, size, peer, &packet) && packet.length == 0);
    CHECK(aether_ipv4_udp_frame(mac, peer, source, destination, 1, 2, 1,
                                payload, sizeof(payload), frame, sizeof(frame)) == 49);
    frame[14 + 6] = 0x20;
    frame[14 + 7] = 0;
    frame[14 + 10] = frame[14 + 11] = 0;
    uint16_t sum = aether_internet_checksum(frame + 14, 20);
    frame[14 + 10] = (uint8_t)(sum >> 8);
    frame[14 + 11] = (uint8_t)sum;
    CHECK(!aether_ipv4_udp_parse(frame, 49, peer, &packet));

    puts("IPv4 UDP framing and validation passed");
    return 0;
}
