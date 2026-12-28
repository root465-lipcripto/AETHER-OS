#include "ipv4_acd.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
    return 1; \
} } while (0)

int main(void) {
    const uint8_t mac[6] = {0x02, 0, 0, 0, 0, 1};
    const uint8_t peer[6] = {0x02, 0, 0, 0, 0, 2};
    const uint8_t address[4] = {192, 0, 2, 42};
    const uint8_t zero[4] = {0};
    uint8_t frame[64];
    struct aether_ipv4_acd acd = {0};
    aether_ipv4_acd_start(&acd, address, 1000);
    CHECK(acd.state == AETHER_IPV4_ACD_PROBING);
    for (unsigned probe = 0; probe < AETHER_IPV4_ACD_PROBE_COUNT; ++probe) {
        size_t size = aether_ipv4_acd_tick(&acd, mac, 1000 + probe * 100, frame, sizeof(frame));
        CHECK(size == 42);
        struct aether_arp_packet packet;
        CHECK(aether_arp_parse(frame, size, &packet));
        CHECK(packet.operation == AETHER_ARP_REQUEST);
        CHECK(!memcmp(packet.sender_mac, mac, sizeof(mac)));
        CHECK(!memcmp(packet.sender_ipv4, zero, sizeof(zero)));
        CHECK(!memcmp(packet.target_ipv4, address, sizeof(address)));
        CHECK(acd.state == AETHER_IPV4_ACD_PROBING);
    }
    CHECK(aether_ipv4_acd_tick(&acd, mac, 1499, frame, sizeof(frame)) == 0);
    CHECK(aether_ipv4_acd_tick(&acd, mac, 1500, frame, sizeof(frame)) == 42);
    struct aether_arp_packet announcement;
    CHECK(aether_arp_parse(frame, 42, &announcement));
    CHECK(!memcmp(announcement.sender_ipv4, address, sizeof(address)));
    CHECK(!memcmp(announcement.target_ipv4, address, sizeof(address)));
    CHECK(acd.state == AETHER_IPV4_ACD_ACTIVE);

    struct aether_arp_packet conflict = {.operation = AETHER_ARP_REPLY};
    memcpy(conflict.sender_mac, peer, sizeof(peer));
    memcpy(conflict.sender_ipv4, address, sizeof(address));
    CHECK(aether_ipv4_acd_receive(&acd, mac, &conflict));
    CHECK(acd.state == AETHER_IPV4_ACD_CONFLICT);
    CHECK(!aether_ipv4_acd_receive(&acd, mac, &conflict));

    aether_ipv4_acd_start(&acd, address, 2000);
    conflict.sender_ipv4[0] = 0; conflict.sender_ipv4[1] = 0;
    conflict.sender_ipv4[2] = 0; conflict.sender_ipv4[3] = 0;
    memcpy(conflict.target_ipv4, address, sizeof(address));
    CHECK(aether_ipv4_acd_receive(&acd, mac, &conflict));
    CHECK(acd.state == AETHER_IPV4_ACD_CONFLICT);
    aether_ipv4_acd_start(&acd, address, 3000);
    memcpy(conflict.sender_mac, mac, sizeof(mac));
    memcpy(conflict.sender_ipv4, address, sizeof(address));
    CHECK(!aether_ipv4_acd_receive(&acd, mac, &conflict));
    puts("IPv4 address conflict detection, probe timing and announcement passed");
    return 0;
}
