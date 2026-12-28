#include "ipv6_router.h"
#include "ipv6_control.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "router test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void checksum(uint8_t *frame, size_t length) {
    frame[56] = frame[57] = 0;
    uint16_t sum = aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, length - 54);
    frame[56] = (uint8_t)(sum >> 8); frame[57] = (uint8_t)sum;
}
int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 2};
    const uint8_t peer_mac[6] = {2, 0, 0, 0, 0, 1};
    uint8_t local[16], frame[256];
    struct aether_router_state state = {.mtu = 1500};
    aether_ipv6_link_local(mac, local);
    CHECK(!aether_router_solicit(mac, local, frame, 69));
    CHECK(aether_router_solicit(mac, local, frame, sizeof(frame)) == 70);
    CHECK(frame[54] == 133 && frame[21] == 255 &&
          aether_icmpv6_checksum(frame + 22, frame + 38, frame + 54, 16) == 0);
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x33; frame[1] = 0x33; frame[5] = 1;
    memcpy(frame + 6, peer_mac, 6);
    frame[12] = 0x86; frame[13] = 0xdd; frame[14] = 0x60;
    frame[18] = 0; frame[19] = 48; frame[20] = 58; frame[21] = 255;
    frame[22] = 0xfe; frame[23] = 0x80; frame[37] = 1;
    frame[38] = 0xff; frame[39] = 2; frame[53] = 1;
    frame[54] = 134; frame[58] = 64; frame[59] = 0xc8; frame[61] = 60;
    frame[70] = 3; frame[71] = 4; frame[72] = 64; frame[73] = 0xc0;
    frame[76] = 0x0e; frame[77] = 0x10; /* valid 3600 */
    frame[80] = 0x07; frame[81] = 0x08; /* preferred 1800 */
    frame[86] = 0x20; frame[87] = 1; frame[88] = 0x0d; frame[89] = 0xb8; frame[91] = 1;
    checksum(frame, 102);
    frame[21] = 254;
    CHECK(!aether_router_advertisement(&state, frame, 102, mac, local, 100));
    frame[21] = 255; frame[71] = 0; checksum(frame, 102);
    CHECK(!aether_router_advertisement(&state, frame, 102, mac, local, 100));
    CHECK(!state.routers[0].valid && !state.prefixes[0].on_link);
    frame[71] = 4; checksum(frame, 102);
    CHECK(aether_router_advertisement(&state, frame, 102, mac, local, 100));
    CHECK(state.routers[0].valid && state.routers[0].preference == 1);
    CHECK(state.managed_config && state.other_config);
    CHECK(state.prefixes[0].on_link && state.prefixes[0].autonomous && state.prefixes[0].length == 64);
    CHECK(state.prefixes[0].autonomous_lifetime == 3600 && state.prefixes[0].preferred_lifetime == 1800);
    frame[59] = 0x08; checksum(frame, 102);
    CHECK(aether_router_advertisement(&state, frame, 102, mac, local, 100));
    CHECK(!state.managed_config && !state.other_config);
    const uint8_t advertised_mac[6] = {2, 0, 0, 0, 0, 1};
    frame[19] = 56; frame[102] = 1; frame[103] = 1;
    memcpy(frame + 104, advertised_mac, 6); checksum(frame, 110);
    CHECK(aether_router_advertisement(&state, frame, 110, mac, local, 100));
    CHECK(state.last_ra_has_link_address && state.last_ra_source[0] == 0xfe &&
          !memcmp(state.last_ra_link_address, advertised_mac, 6));
    frame[104] = 3; checksum(frame, 110);
    CHECK(!aether_router_advertisement(&state, frame, 110, mac, local, 100));
    CHECK(state.last_ra_has_link_address && !memcmp(state.last_ra_link_address, advertised_mac, 6));
    frame[104] = advertised_mac[0]; frame[19] = 48; checksum(frame, 102);
    CHECK(aether_router_advertisement(&state, frame, 102, mac, local, 100));
    CHECK(!state.last_ra_has_link_address);
    /* RDNSS has its own lifetime and preserves the advertised order. */
    const uint8_t dns1[16] = {0x20, 1, 0x0d, 0xb8, [15] = 1};
    const uint8_t dns2[16] = {0xfe, 0x80, [15] = 0x53};
    frame[19] = 88;
    frame[102] = 25; frame[103] = 5;
    frame[104] = frame[105] = 0;
    frame[106] = frame[107] = frame[108] = 0; frame[109] = 10;
    memcpy(frame + 110, dns1, 16); memcpy(frame + 126, dns2, 16);
    frame[126] = 0xff; checksum(frame, 142);
    CHECK(aether_router_advertisement(&state, frame, 142, mac, local, 100));
    CHECK(!state.dns_count);
    frame[126] = dns2[0]; checksum(frame, 142);
    CHECK(aether_router_advertisement(&state, frame, 142, mac, local, 100));
    CHECK(state.dns_count == 2 && !memcmp(state.dns[0].address, dns1, 16) &&
          !memcmp(state.dns[1].address, dns2, 16));
    frame[19] = 72; frame[103] = 3;
    frame[106] = frame[107] = frame[108] = frame[109] = 0xff;
    checksum(frame, 126);
    CHECK(aether_router_advertisement(&state, frame, 126, mac, local, 200));
    CHECK(state.dns[0].lifetime == UINT32_MAX);
    memcpy(frame + 110, dns2, 16);
    frame[106] = frame[107] = frame[108] = frame[109] = 0;
    checksum(frame, 126);
    CHECK(aether_router_advertisement(&state, frame, 126, mac, local, 300));
    CHECK(state.dns_count == 1 && !memcmp(state.dns[0].address, dns1, 16));
    frame[109] = 1; checksum(frame, 126);
    CHECK(aether_router_advertisement(&state, frame, 126, mac, local, 300));
    CHECK(state.dns_count == 2);
    aether_router_expire(&state, 400);
    CHECK(state.dns_count == 1 && !memcmp(state.dns[0].address, dns1, 16));
    CHECK(aether_router_remaining(UINT32_MAX, 0, UINT64_MAX) == UINT32_MAX);
    aether_router_expire(&state, 6100);
    CHECK(state.routers[0].valid && state.prefixes[0].on_link);
    aether_router_expire(&state, 6300);
    CHECK(!state.routers[0].valid && state.dns_count == 1);
    aether_router_expire(&state, 360300);
    CHECK(!state.prefixes[0].on_link && !state.prefixes[0].autonomous);
    CHECK(state.dns_count == 1 && state.dns[0].lifetime == UINT32_MAX);
    struct aether_router_state full = {0};
    frame[19] = 200; frame[103] = 19;
    frame[106] = frame[107] = frame[108] = 0; frame[109] = 60;
    for (unsigned i = 0; i < 9; ++i) {
        memcpy(frame + 110 + 16 * i, dns1, 16);
        frame[125 + 16 * i] = (uint8_t)(i + 1);
    }
    checksum(frame, 254);
    CHECK(aether_router_advertisement(&full, frame, 254, mac, local, 500));
    CHECK(full.dns_count == AETHER_RDNSS_COUNT);
    for (unsigned i = 0; i < AETHER_RDNSS_COUNT; ++i) CHECK(full.dns[i].address[15] == i + 1);
    /* An even RDNSS length is ignored while other valid RA options still apply. */
    frame[19] = 80; frame[103] = 4;
    checksum(frame, 134);
    struct aether_router_state invalid = {0};
    CHECK(aether_router_advertisement(&invalid, frame, 134, mac, local, 500));
    CHECK(!invalid.dns_count && invalid.routers[0].valid);
    struct aether_router_state suffixes = {0};
    const uint8_t names[] = {7, 'E','x','a','m','p','l','e', 4, 't','e','s','t', 0,
                             3, 'l','a','b', 4, 't','e','s','t', 0};
    frame[19] = 80; frame[102] = 31; frame[103] = 4;
    frame[104] = frame[105] = frame[106] = frame[107] = frame[108] = 0; frame[109] = 5;
    memcpy(frame + 110, names, sizeof(names));
    frame[124] = 0xc0; checksum(frame, 134);
    CHECK(aether_router_advertisement(&suffixes, frame, 134, mac, local, 100));
    CHECK(!suffixes.search_count);
    memcpy(frame + 110, names, sizeof(names)); checksum(frame, 134);
    CHECK(aether_router_advertisement(&suffixes, frame, 134, mac, local, 100));
    CHECK(suffixes.search_count == 2 && !strcmp(suffixes.search[0].name, "example.test") &&
          !strcmp(suffixes.search[1].name, "lab.test"));
    uint32_t generation = suffixes.search_generation;
    frame[19] = 72; frame[103] = 3;
    memcpy(frame + 110, names, 14); frame[124] = frame[125] = 0;
    frame[106] = frame[107] = frame[108] = frame[109] = 0xff; checksum(frame, 126);
    CHECK(aether_router_advertisement(&suffixes, frame, 126, mac, local, 200));
    CHECK(suffixes.search[0].lifetime == UINT32_MAX && suffixes.search_generation != generation);
    aether_router_expire(&suffixes, 600);
    CHECK(suffixes.search_count == 1 && !strcmp(suffixes.search[0].name, "example.test"));
    frame[106] = frame[107] = frame[108] = frame[109] = 0; checksum(frame, 126);
    CHECK(aether_router_advertisement(&suffixes, frame, 126, mac, local, 700));
    CHECK(!suffixes.search_count);
    struct aether_router_state search_full = {0};
    frame[19] = 80; frame[103] = 4;
    frame[109] = 60;
    memset(frame + 110, 0, 24);
    for (unsigned i = 0; i < 7; ++i) {
        frame[110 + 3 * i] = 1;
        frame[111 + 3 * i] = (uint8_t)('a' + i);
    }
    checksum(frame, 134);
    CHECK(aether_router_advertisement(&search_full, frame, 134, mac, local, 800));
    CHECK(search_full.search_count == AETHER_DNSSL_COUNT);
    for (unsigned i = 0; i < AETHER_DNSSL_COUNT; ++i) CHECK(search_full.search[i].name[0] == (char)('a' + i));
    puts("IPv6 router discovery tests passed");
    return 0;
}
