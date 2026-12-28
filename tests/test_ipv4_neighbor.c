#include "ipv4_neighbor.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
    return 1; \
} } while (0)

int main(void) {
    const uint8_t local_mac[6] = {0x02, 0, 0, 0, 0, 1};
    const uint8_t peer_mac[6] = {0x02, 0, 0, 0, 0, 2};
    const uint8_t local_ip[4] = {192, 0, 2, 42};
    const uint8_t peer_ip[4] = {192, 0, 2, 53};
    struct aether_ipv4_neighbor_cache cache = {0};
    uint8_t frame[64], result_mac[6];
    CHECK(aether_ipv4_neighbor_resolve(&cache, peer_ip, 0));
    CHECK(!aether_ipv4_neighbor_lookup(&cache, peer_ip, 0, result_mac));
    for (unsigned probe = 0; probe < AETHER_IPV4_NEIGHBOR_MAX_PROBES; ++probe) {
        size_t size = aether_ipv4_neighbor_poll(&cache, probe * 100, local_mac, local_ip,
                                                frame, sizeof(frame));
        struct aether_arp_packet packet;
        CHECK(size == 42 && aether_arp_parse(frame, size, &packet));
        CHECK(packet.operation == AETHER_ARP_REQUEST);
        CHECK(!memcmp(packet.sender_ipv4, local_ip, 4));
        CHECK(!memcmp(packet.target_ipv4, peer_ip, 4));
        CHECK(aether_ipv4_neighbor_poll(&cache, probe * 100 + 99, local_mac, local_ip,
                                        frame, sizeof(frame)) == 0);
    }
    CHECK(aether_ipv4_neighbor_poll(&cache, 300, local_mac, local_ip, frame, sizeof(frame)) == 0);
    CHECK(cache.entries[0].state == AETHER_IPV4_NEIGHBOR_FAILED);
    CHECK(aether_ipv4_neighbor_failed(&cache, peer_ip));
    CHECK(!aether_ipv4_neighbor_lookup(&cache, peer_ip, 300, result_mac));
    CHECK(aether_ipv4_neighbor_resolve(&cache, peer_ip, 301));
    CHECK(!aether_ipv4_neighbor_failed(&cache, peer_ip));

    struct aether_arp_packet learned = {.operation = AETHER_ARP_REPLY};
    memcpy(learned.sender_mac, peer_mac, sizeof(peer_mac));
    memcpy(learned.sender_ipv4, peer_ip, sizeof(peer_ip));
    aether_ipv4_neighbor_learn(&cache, &learned, 400);
    CHECK(aether_ipv4_neighbor_lookup(&cache, peer_ip, 400, result_mac));
    CHECK(!memcmp(result_mac, peer_mac, sizeof(peer_mac)));
    CHECK(aether_ipv4_neighbor_lookup(&cache, peer_ip,
        400 + AETHER_IPV4_NEIGHBOR_REACHABLE_TICKS, result_mac));
    CHECK(cache.entries[0].state == AETHER_IPV4_NEIGHBOR_STALE);

    learned.sender_ipv4[0] = 0;
    learned.sender_ipv4[1] = 0;
    learned.sender_ipv4[2] = 0;
    learned.sender_ipv4[3] = 0;
    memcpy(learned.sender_mac, peer_mac, sizeof(peer_mac));
    aether_ipv4_neighbor_learn(&cache, &learned, 5000);
    CHECK(aether_ipv4_neighbor_lookup(&cache, peer_ip, 5000, result_mac));
    puts("IPv4 neighbor resolution, retry bounds, learning and aging passed");
    return 0;
}
