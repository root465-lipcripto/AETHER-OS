#include "ipv6_neighbor.h"
#include "ipv6_control.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "neighbor test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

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
    CHECK(!aether_neighbor_lookup(&cache, target, 10 + AETHER_NEIGHBOR_REACHABLE_TICKS, found));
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
