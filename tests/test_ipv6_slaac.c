#include "ipv6_slaac.h"
#include "ipv6_control.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "SLAAC test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 1};
    uint8_t local[16], frame[102] = {0}, probe[100];
    struct aether_slaac state = {0};
    aether_ipv6_link_local(mac, local);
    frame[12] = 0x86; frame[13] = 0xdd; frame[14] = 0x60;
    frame[19] = 48; frame[20] = 58; frame[21] = 255; frame[54] = 134;
    frame[70] = 3; frame[71] = 4; frame[72] = 64; frame[73] = 0x40;
    frame[86] = 0x20; frame[87] = 1; frame[88] = 0x0d; frame[89] = 0xb8;
    put32(frame + 74, 10000); put32(frame + 78, 9000);
    aether_slaac_advertisement(&state, frame, sizeof(frame), local, 0);
    CHECK(state.addresses[0].state == AETHER_SLAAC_TENTATIVE);
    CHECK(aether_slaac_probe(&state, mac, 0, probe, sizeof(probe)) == 78);
    CHECK(!aether_slaac_probe(&state, mac, 0, probe, sizeof(probe)));
    aether_slaac_tick(&state, 99);
    CHECK(state.addresses[0].state == AETHER_SLAAC_TENTATIVE);
    aether_slaac_tick(&state, 100);
    CHECK(state.addresses[0].state == AETHER_SLAAC_PREFERRED);
    put32(frame + 74, 10); put32(frame + 78, 0);
    aether_slaac_advertisement(&state, frame, sizeof(frame), local, 100);
    CHECK(state.addresses[0].state == AETHER_SLAAC_DEPRECATED && state.addresses[0].valid_seconds == 7200);
    aether_slaac_advertisement(&state, frame, sizeof(frame), local, 200);
    CHECK(state.addresses[0].valid_since == 100 && state.addresses[0].valid_seconds == 7200);
    put32(frame + 74, 8000); put32(frame + 78, 100);
    aether_slaac_advertisement(&state, frame, sizeof(frame), local, 300);
    CHECK(state.addresses[0].state == AETHER_SLAAC_PREFERRED && state.addresses[0].valid_seconds == 8000);
    aether_slaac_tick(&state, 10300);
    CHECK(state.addresses[0].state == AETHER_SLAAC_DEPRECATED);
    aether_slaac_tick(&state, 800300);
    CHECK(state.addresses[0].state == AETHER_SLAAC_EMPTY);
    put32(frame + 74, UINT32_MAX); put32(frame + 78, UINT32_MAX);
    aether_slaac_advertisement(&state, frame, sizeof(frame), local, 800400);
    CHECK(aether_slaac_probe(&state, mac, 800400, probe, sizeof(probe)) == 78);
    probe[6] = 4; /* another interface's DAD solicitation */
    aether_slaac_receive(&state, probe, 78, mac);
    CHECK(state.addresses[0].state == AETHER_SLAAC_DUPLICATE);
    aether_slaac_tick(&state, 900000);
    CHECK(state.addresses[0].state == AETHER_SLAAC_DUPLICATE);
    puts("IPv6 SLAAC lifetime and DAD tests passed");
    return 0;
}
