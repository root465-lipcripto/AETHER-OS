#include "ipv6_neighbor.h"
#include "ipv6_control.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "neighbor test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

static void checksum_frame(uint8_t frame[86]) {
    frame[56] = frame[57] = 0;
    uint16_t sum = aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, 32);
    frame[56] = (uint8_t)(sum >> 8); frame[57] = (uint8_t)sum;
}

int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 1};
    uint8_t local[16], target[16] = {0xfe, 0x80, [15] = 1};
    uint8_t frame[100], found[6];
    struct aether_neighbor_cache cache = {0};
    aether_ipv6_link_local(mac, local);
    CHECK(aether_neighbor_on_link(target));
    CHECK(!aether_neighbor_solicit(mac, local, local, frame, sizeof(frame)));
    CHECK(!aether_neighbor_solicit(mac, local, target, frame, 85));
    CHECK(aether_neighbor_solicit(mac, local, target, frame, sizeof(frame)) == 86);
    CHECK(frame[54] == 135 && frame[78] == 1 && frame[79] == 1);
    CHECK(aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, 32) == 0);
    CHECK(!aether_neighbor_lookup(&cache, target, 0, found));
    aether_neighbor_confirm(&cache, target, mac, 10);
    CHECK(aether_neighbor_lookup(&cache, target, 10 + AETHER_NEIGHBOR_REACHABLE_TICKS - 1, found));
    CHECK(!memcmp(found, mac, 6));
    uint64_t stale = 10 + AETHER_NEIGHBOR_REACHABLE_TICKS;
    CHECK(aether_neighbor_lookup(&cache, target, stale, found));
    CHECK(cache.entries[0].state == AETHER_NEIGHBOR_DELAY);
    CHECK(!aether_neighbor_poll(&cache, stale + AETHER_NEIGHBOR_DELAY_TICKS - 1,
                                mac, local, frame, sizeof(frame)));
    uint64_t probe = stale + AETHER_NEIGHBOR_DELAY_TICKS;
    CHECK(aether_neighbor_poll(&cache, probe, mac, local, frame, sizeof(frame)) == 86);
    CHECK(!memcmp(frame, mac, 6) && !memcmp(frame + 38, target, 16));
    CHECK(aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, 32) == 0);
    CHECK(!aether_neighbor_poll(&cache, probe + 1, mac, local, frame, sizeof(frame)));
    CHECK(aether_neighbor_poll(&cache, probe + 100, mac, local, frame, sizeof(frame)) == 86);
    memcpy(frame + 22, target, 16);
    memcpy(frame + 38, local, 16);
    frame[54] = 136; frame[58] = 0x60; frame[78] = 2;
    checksum_frame(frame);
    CHECK(aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    CHECK(cache.entries[0].state == AETHER_NEIGHBOR_REACHABLE);
    frame[85] = 2; frame[58] = 0x40; checksum_frame(frame);
    CHECK(aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    CHECK(cache.entries[0].state == AETHER_NEIGHBOR_STALE && cache.entries[0].mac[5] == 1);
    frame[58] = 0x60; checksum_frame(frame);
    CHECK(aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    CHECK(cache.entries[0].state == AETHER_NEIGHBOR_REACHABLE && cache.entries[0].mac[5] == 2);
    frame[85] = 3; frame[58] = 0x20; checksum_frame(frame);
    CHECK(aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    CHECK(cache.entries[0].state == AETHER_NEIGHBOR_STALE && cache.entries[0].mac[5] == 3);
    const uint8_t all_nodes[16] = {0xff, 2, [15] = 1};
    const uint8_t multicast_mac[6] = {0x33, 0x33, 0, 0, 0, 1};
    memcpy(frame, multicast_mac, 6); memcpy(frame + 38, all_nodes, 16);
    checksum_frame(frame);
    CHECK(aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    frame[58] = 0x60; checksum_frame(frame);
    CHECK(!aether_neighbor_refresh(&cache, frame, 86, mac, local, probe + 101));
    aether_neighbor_confirm(&cache, target, mac, probe + 101);
    CHECK(aether_neighbor_lookup(&cache, target, probe + 102, found));
    uint64_t again = probe + 101 + AETHER_NEIGHBOR_REACHABLE_TICKS;
    CHECK(aether_neighbor_lookup(&cache, target, again, found));
    again += AETHER_NEIGHBOR_DELAY_TICKS;
    for (unsigned i = 0; i < 3; ++i)
        CHECK(aether_neighbor_poll(&cache, again + i * 100, mac, local, frame, sizeof(frame)) == 86);
    CHECK(!aether_neighbor_poll(&cache, again + 300, mac, local, frame, sizeof(frame)));
    CHECK(!aether_neighbor_lookup(&cache, target, again + 300, found));
    for (unsigned i = 1; i <= AETHER_NEIGHBOR_CACHE_SIZE + 1; ++i) {
        target[15] = (uint8_t)i;
        aether_neighbor_confirm(&cache, target, mac, 100);
    }
    target[15] = 1;
    CHECK(!aether_neighbor_lookup(&cache, target, 101, found));
    target[15] = AETHER_NEIGHBOR_CACHE_SIZE + 1;
    CHECK(aether_neighbor_lookup(&cache, target, 101, found));
    target[0] = 0xff;
    CHECK(!aether_neighbor_on_link(target));
    aether_neighbor_confirm(&cache, target, mac, 100);
    CHECK(!aether_neighbor_lookup(&cache, target, 101, found));
    puts("IPv6 neighbor cache tests passed");
    return 0;
}
