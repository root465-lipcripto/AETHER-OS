#include "ipv6_control.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "IPv6 control test failed at line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static void checksum_frame(uint8_t *frame, size_t length) {
    frame[56] = frame[57] = 0;
    uint16_t checksum = aether_icmpv6_checksum(frame + 22, frame + 38,
                                               frame + 54, length - 54);
    frame[56] = (uint8_t)(checksum >> 8);
    frame[57] = (uint8_t)checksum;
}

int main(void) {
    const uint8_t mac[6] = {0x52, 0x54, 0, 0x12, 0x34, 0x56};
    const uint8_t peer_mac[6] = {2, 0, 0, 0, 0, 1};
    const uint8_t peer[16] = {[0] = 0xfe, [1] = 0x80, [15] = 1};
    const uint8_t solicited[16] = {[0] = 0xff, [1] = 2, [11] = 1, [12] = 0xff, [13] = 0x12, [14] = 0x34, [15] = 0x56};
    const uint8_t multicast_mac[6] = {0x33, 0x33, 0xff, 0x12, 0x34, 0x56};
    uint8_t local[16], frame[128] = {0}, reply[100];
    size_t reply_length = 0;
    aether_ipv6_link_local(mac, local);
    CHECK(local[0] == 0xfe && local[1] == 0x80 && local[8] == 0x50 &&
          local[9] == 0x54 && local[11] == 0xff && local[12] == 0xfe && local[15] == 0x56);
    CHECK(aether_ipv6_dad_probe(mac, local, frame, 77) == 0);
    CHECK(aether_ipv6_dad_probe(mac, local, frame, sizeof(frame)) == 78);
    CHECK(aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, 24) == 0);
    CHECK(!aether_ipv6_dad_conflict(frame, 78, mac, local));
    memcpy(frame + 6, peer_mac, 6);
    CHECK(aether_ipv6_dad_conflict(frame, 78, mac, local));
    frame[56] ^= 1;
    CHECK(!aether_ipv6_dad_conflict(frame, 78, mac, local));
    memcpy(frame, multicast_mac, 6);
    memcpy(frame + 6, peer_mac, 6);
    frame[12] = 0x86; frame[13] = 0xdd; frame[14] = 0x60;
    frame[19] = 32; frame[20] = 58; frame[21] = 255;
    memcpy(frame + 22, peer, 16); memcpy(frame + 38, solicited, 16);
    frame[54] = 135; memcpy(frame + 62, local, 16);
    frame[78] = 1; frame[79] = 1; memcpy(frame + 80, peer_mac, 6);
    checksum_frame(frame, 86);
    CHECK(aether_ipv6_control_reply(frame, 86, mac, local, reply, sizeof(reply), &reply_length));
    CHECK(reply_length == 86 && reply[54] == 136 && reply[58] == 0x60 &&
          memcmp(reply, peer_mac, 6) == 0 && memcmp(reply + 38, peer, 16) == 0 &&
          aether_icmpv6_checksum(reply + 22, reply + 38, reply + 54, 32) == 0);
    CHECK(!aether_ipv6_control_reply(frame, 86, mac, local, reply, 85, &reply_length));
    CHECK(!aether_ipv6_control_reply(frame, 85, mac, local, reply, sizeof(reply), &reply_length));
    frame[56] ^= 1;
    CHECK(!aether_ipv6_control_reply(frame, 86, mac, local, reply, sizeof(reply), &reply_length));
    checksum_frame(frame, 86);
    frame[21] = 64;
    CHECK(!aether_ipv6_control_reply(frame, 86, mac, local, reply, sizeof(reply), &reply_length));
    frame[21] = 255; frame[79] = 0; checksum_frame(frame, 86);
    CHECK(!aether_ipv6_control_reply(frame, 86, mac, local, reply, sizeof(reply), &reply_length));
    frame[79] = 1; memset(frame + 22, 0, 16); checksum_frame(frame, 86);
    CHECK(!aether_ipv6_control_reply(frame, 86, mac, local, reply, sizeof(reply), &reply_length));
    frame[19] = 24; checksum_frame(frame, 78);
    CHECK(aether_ipv6_control_reply(frame, 78, mac, local, reply, sizeof(reply), &reply_length));
    CHECK(reply[58] == 0x20 && reply[38] == 0xff && reply[53] == 1);

    memcpy(frame, mac, 6); memcpy(frame + 22, peer, 16); memcpy(frame + 38, local, 16);
    frame[19] = 9; frame[21] = 64; frame[54] = 128; frame[55] = 0;
    frame[58] = 1; frame[59] = 2; frame[60] = 3; frame[61] = 4; frame[62] = 5;
    checksum_frame(frame, 63);
    CHECK(aether_ipv6_control_reply(frame, 63, mac, local, reply, sizeof(reply), &reply_length));
    CHECK(reply_length == 63 && reply[54] == 129 && memcmp(reply + 58, frame + 58, 5) == 0 &&
          aether_icmpv6_checksum(reply + 22, reply + 38, reply + 54, 9) == 0);

    const uint8_t global_peer[16] = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1};
    memset(frame, 0, 110);
    memcpy(frame, mac, 6); memcpy(frame + 6, peer_mac, 6);
    frame[12] = 0x86; frame[13] = 0xdd; frame[14] = 0x60;
    frame[19] = 56; frame[20] = 58; frame[21] = 64;
    memcpy(frame + 22, peer, 16); memcpy(frame + 38, local, 16);
    frame[54] = 2; frame[61] = 0x00; frame[60] = 0x05;
    frame[62] = 0x60; frame[66] = 0x05; frame[67] = 0x78; frame[68] = 6;
    memcpy(frame + 70, local, 16); memcpy(frame + 86, global_peer, 16);
    frame[102] = 0x9c; frame[103] = 0x40;
    frame[104] = 0x1f; frame[105] = 0x90;
    frame[109] = 7;
    checksum_frame(frame, 110);
    struct aether_ipv6_packet_too_big too_big;
    CHECK(aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    CHECK(too_big.mtu == 1280 && too_big.source_port == 40000 &&
          too_big.destination_port == 8080 && too_big.tcp_sequence == 7 &&
          memcmp(too_big.quoted_source, local, 16) == 0 &&
          memcmp(too_big.quoted_destination, global_peer, 16) == 0);
    frame[56] ^= 1;
    CHECK(!aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    checksum_frame(frame, 110);
    frame[70] ^= 1; checksum_frame(frame, 110);
    CHECK(!aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    frame[70] ^= 1; checksum_frame(frame, 110);
    frame[68] = 17; checksum_frame(frame, 110);
    CHECK(!aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    frame[68] = 6; frame[67] = 0; frame[66] = 4; checksum_frame(frame, 110);
    CHECK(!aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    frame[66] = 5; memset(frame + 86, 0, 16); checksum_frame(frame, 110);
    CHECK(!aether_ipv6_packet_too_big_parse(frame, 110, mac, local, &too_big));
    puts("IPv6 control reply tests passed");
    return 0;
}
