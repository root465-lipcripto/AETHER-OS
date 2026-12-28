#include "ipv4_arp.h"
#include "net_packet.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static uint16_t read16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static void write16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

int main(void) {
    const uint8_t mac[6] = {0x52, 0x54, 0, 0x12, 0x34, 0x56};
    const uint8_t peer[6] = {0x52, 0x54, 0, 0x65, 0x43, 0x21};
    const uint8_t address[4] = {192, 0, 2, 10};
    const uint8_t peer_address[4] = {192, 0, 2, 1};
    const uint8_t zero_address[4] = {0};
    const uint8_t zero_mac[6] = {0};
    uint8_t frame[42];
    struct aether_arp_packet packet;

    CHECK(aether_arp_request(mac, address, peer_address, frame, 41) == 0);
    CHECK(aether_arp_request(mac, address, peer_address, frame, sizeof(frame)) == sizeof(frame));
    CHECK(read16(frame + 12) == AETHER_ETHERNET_TYPE_ARP);
    for (unsigned i = 0; i < 6; ++i) CHECK(frame[i] == 0xff);
    CHECK(aether_arp_parse(frame, sizeof(frame), &packet));
    CHECK(packet.operation == AETHER_ARP_REQUEST);
    for (unsigned i = 0; i < 6; ++i) CHECK(packet.sender_mac[i] == mac[i] && packet.target_mac[i] == 0);
    for (unsigned i = 0; i < 4; ++i)
        CHECK(packet.sender_ipv4[i] == address[i] && packet.target_ipv4[i] == peer_address[i]);
    CHECK(!aether_arp_parse(frame, sizeof(frame) - 1, &packet));

    /* An RFC 5227 probe uses 0.0.0.0 as sender protocol address. */
    CHECK(aether_arp_request(mac, zero_address, peer_address, frame, sizeof(frame)) == sizeof(frame));
    CHECK(aether_arp_parse(frame, sizeof(frame), &packet));
    CHECK(packet.operation == AETHER_ARP_REQUEST && packet.sender_ipv4[0] == 0);

    CHECK(aether_arp_reply(mac, address, peer, peer_address, frame, sizeof(frame)) == sizeof(frame));
    CHECK(frame[0] == peer[0] && frame[5] == peer[5]);
    CHECK(aether_arp_parse(frame, sizeof(frame), &packet));
    CHECK(packet.operation == AETHER_ARP_REPLY);
    for (unsigned i = 0; i < 6; ++i)
        CHECK(packet.sender_mac[i] == mac[i] && packet.target_mac[i] == peer[i]);
    for (unsigned i = 0; i < 4; ++i)
        CHECK(packet.sender_ipv4[i] == address[i] && packet.target_ipv4[i] == peer_address[i]);

    const unsigned arp = 14;
    write16(frame + arp, 2);
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    write16(frame + arp, 1);
    write16(frame + arp + 2, AETHER_ETHERNET_TYPE_IPV6);
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    write16(frame + arp + 2, AETHER_ETHERNET_TYPE_IPV4);
    frame[arp + 4] = 5;
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    frame[arp + 4] = 6;
    write16(frame + arp + 6, 3);
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    write16(frame + arp + 6, AETHER_ARP_REPLY);
    frame[arp + 8] ^= 1;
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    frame[arp + 8] ^= 1;
    frame[arp + 24] = frame[arp + 25] = frame[arp + 26] = frame[arp + 27] = 0;
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));
    frame[arp + 27] = 1;
    for (unsigned i = 0; i < 6; ++i) frame[arp + 18 + i] = zero_mac[i];
    CHECK(!aether_arp_parse(frame, sizeof(frame), &packet));

    puts("IPv4 ARP framing and validation passed");
    return 0;
}
