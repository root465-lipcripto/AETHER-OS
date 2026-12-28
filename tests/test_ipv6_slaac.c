#include "ipv6_slaac.h"
#include "ipv6_control.h"
#include "slaac_iid.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "SLAAC test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
struct iid_context { uint8_t secret[32], interface_id[6]; };
static bool derive_iid(void *opaque, const uint8_t prefix[8], uint32_t counter,
                       uint8_t iid[8]) {
    const struct iid_context *context = opaque;
    return aether_slaac_stable_iid(context->secret, sizeof(context->secret), prefix,
        context->interface_id, sizeof(context->interface_id), 0, 0, counter, iid);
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
    struct aether_slaac leased = {0};
    const uint8_t lease[16] = {0x20, 1, 0x0d, 0xb8, [15] = 0x42};
    CHECK(aether_slaac_dhcp_address(&leased, lease, 50, 100, 1000));
    CHECK(leased.addresses[0].dhcp_owned && leased.addresses[0].state == AETHER_SLAAC_TENTATIVE);
    CHECK(aether_slaac_probe(&leased, mac, 1000, probe, sizeof(probe)) == 78);
    aether_slaac_tick(&leased, 1100);
    CHECK(leased.addresses[0].state == AETHER_SLAAC_PREFERRED);
    CHECK(aether_slaac_dhcp_address(&leased, lease, 0, 100, 1200));
    CHECK(leased.addresses[0].state == AETHER_SLAAC_DEPRECATED);
    CHECK(aether_slaac_dhcp_address(&leased, lease, 0, 0, 1300));
    CHECK(leased.addresses[0].state == AETHER_SLAAC_EMPTY);
    const uint8_t link_local[16] = {0xfe, 0x80, [15] = 1};
    const uint8_t multicast[16] = {0xff, 2, [15] = 1};
    CHECK(!aether_slaac_dhcp_address(&leased, link_local, 1, 2, 0));
    CHECK(!aether_slaac_dhcp_address(&leased, multicast, 1, 2, 0));
    CHECK(!aether_slaac_dhcp_address(&leased, lease, 3, 2, 0));
    struct iid_context context = {0};
    for (unsigned i = 0; i < sizeof(context.secret); ++i) context.secret[i] = (uint8_t)(i + 1u);
    memcpy(context.interface_id, mac, sizeof(mac));
    struct aether_slaac stable = {0};
    aether_slaac_advertisement_iid(&stable, frame, sizeof(frame), derive_iid, &context, 0);
    CHECK(stable.addresses[0].state == AETHER_SLAAC_TENTATIVE);
    CHECK(memcmp(stable.addresses[0].prefix, frame + 86, 8) == 0);
    uint8_t initial[8], next[8];
    CHECK(derive_iid(&context, stable.addresses[0].prefix, 0, initial));
    CHECK(memcmp(stable.addresses[0].address + 8, initial, 8) == 0);
    CHECK(aether_slaac_probe(&stable, mac, 0, probe, sizeof(probe)) == 78);
    probe[6] = 4;
    aether_slaac_receive(&stable, probe, 78, mac);
    CHECK(aether_slaac_retry_duplicates(&stable, derive_iid, &context) == 1);
    CHECK(stable.addresses[0].state == AETHER_SLAAC_TENTATIVE && stable.addresses[0].dad_counter == 1);
    CHECK(derive_iid(&context, stable.addresses[0].prefix, 1, next));
    CHECK(memcmp(stable.addresses[0].address + 8, next, 8) == 0 && memcmp(initial, next, 8) != 0);
    CHECK(aether_slaac_probe(&stable, mac, 1, probe, sizeof(probe)) == 78);
    probe[6] = 4;
    aether_slaac_receive(&stable, probe, 78, mac);
    CHECK(aether_slaac_retry_duplicates(&stable, derive_iid, &context) == 1);
    CHECK(stable.addresses[0].dad_counter == 2 && stable.addresses[0].state == AETHER_SLAAC_TENTATIVE);
    CHECK(aether_slaac_probe(&stable, mac, 2, probe, sizeof(probe)) == 78);
    probe[6] = 4;
    aether_slaac_receive(&stable, probe, 78, mac);
    CHECK(aether_slaac_retry_duplicates(&stable, derive_iid, &context) == 0);
    CHECK(stable.addresses[0].state == AETHER_SLAAC_DUPLICATE && stable.addresses[0].dad_counter == 2);
    puts("IPv6 SLAAC, RFC 7217 IID, bounded DAD retry and DHCPv6 address tests passed");
    return 0;
}
