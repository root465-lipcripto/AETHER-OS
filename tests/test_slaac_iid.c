#include "../userspace/slaac_iid.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "SLAAC IID check failed at line %d: %s\n", __LINE__, #x); \
    return 1; \
} } while (0)

static bool same(const uint8_t a[8], const uint8_t b[8]) {
    for (unsigned i = 0; i < 8; ++i) if (a[i] != b[i]) return false;
    return true;
}

int main(void) {
    uint8_t secret[16], prefix[8] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 1};
    uint8_t iface[] = "aether0", network[] = "lab-net";
    uint8_t iid[8], repeat[8], changed[8], expected[8] =
        {0x06, 0xe1, 0xb7, 0x03, 0x7a, 0xeb, 0x24, 0xdf};
    for (unsigned i = 0; i < sizeof(secret); ++i) secret[i] = (uint8_t)i;

    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 0, iid));
    CHECK(same(iid, expected));
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 0, repeat));
    CHECK(same(iid, repeat));

    uint8_t other_prefix[8];
    for (unsigned i = 0; i < 8; ++i) other_prefix[i] = prefix[i];
    other_prefix[7]++;
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), other_prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 0, changed));
    CHECK(!same(iid, changed));
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 1, changed));
    CHECK(!same(iid, changed));
    uint32_t dad_counter = 0;
    CHECK(aether_slaac_iid_retry(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, &dad_counter, changed));
    CHECK(dad_counter == 1 && !same(iid, changed));
    CHECK(aether_slaac_iid_retry(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, &dad_counter, repeat));
    CHECK(dad_counter == 2 && !same(changed, repeat));
    uint8_t final_iid[8];
    for (unsigned i = 0; i < sizeof(final_iid); ++i) final_iid[i] = repeat[i];
    CHECK(!aether_slaac_iid_retry(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, &dad_counter, repeat));
    CHECK(dad_counter == 2 && same(final_iid, repeat));
    uint8_t other_iface[] = "aether1";
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, other_iface,
        sizeof(other_iface) - 1u, network, sizeof(network) - 1u, 0, changed));
    CHECK(!same(iid, changed));
    uint8_t other_network[] = "lab-net-2";
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, other_network, sizeof(other_network) - 1u, 0, changed));
    CHECK(!same(iid, changed));
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, 0, 0, 0, changed));
    CHECK(!same(iid, changed));
    secret[0] ^= 0x80;
    CHECK(aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 0, changed));
    CHECK(!same(iid, changed));

    CHECK(!aether_slaac_stable_iid(secret, 15, prefix, iface,
        sizeof(iface) - 1u, network, sizeof(network) - 1u, 0, changed));
    CHECK(!aether_slaac_stable_iid(secret, sizeof(secret), prefix, 0, 0,
        network, sizeof(network) - 1u, 0, changed));
    CHECK(!aether_slaac_stable_iid(secret, sizeof(secret), prefix, iface,
        sizeof(iface) - 1u, 0, 1, 0, changed));
    puts("RFC 7217 stable IID derivation passed");
    return 0;
}
