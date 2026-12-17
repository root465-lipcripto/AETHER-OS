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
    uint8_t local[16], frame[128];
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
    frame[54] = 134; frame[58] = 64; frame[59] = 8; frame[61] = 60;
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
    CHECK(state.prefixes[0].on_link && state.prefixes[0].autonomous && state.prefixes[0].length == 64);
    CHECK(state.prefixes[0].autonomous_lifetime == 3600 && state.prefixes[0].preferred_lifetime == 1800);
    CHECK(aether_router_remaining(UINT32_MAX, 0, UINT64_MAX) == UINT32_MAX);
    aether_router_expire(&state, 6100);
    CHECK(!state.routers[0].valid && state.prefixes[0].on_link);
    aether_router_expire(&state, 360100);
    CHECK(!state.prefixes[0].on_link && !state.prefixes[0].autonomous);
    puts("IPv6 router discovery tests passed");
    return 0;
}
