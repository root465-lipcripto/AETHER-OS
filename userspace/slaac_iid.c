#include "slaac_iid.h"
#include "sha256.h"

static void put16(uint8_t out[2], size_t value) {
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static void put32(uint8_t out[4], uint32_t value) {
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

bool aether_slaac_stable_iid(const uint8_t *secret, size_t secret_length,
    const uint8_t prefix[8], const uint8_t *net_iface, size_t net_iface_length,
    const uint8_t *network_id, size_t network_id_length, uint32_t dad_counter,
    uint8_t iid[AETHER_SLAAC_IID_BYTES]) {
    static const uint8_t domain[] = "AETHER RFC7217 IID v1";
    uint8_t input[sizeof(domain) + 8u + 2u + AETHER_SLAAC_IID_IFACE_MAX +
                  2u + AETHER_SLAAC_IID_NETWORK_MAX + 4u];
    uint8_t digest[AETHER_SHA256_SIZE];
    size_t used = 0;
    if (!secret || secret_length < AETHER_SLAAC_IID_SECRET_MIN || !prefix ||
        !net_iface || !net_iface_length || net_iface_length > AETHER_SLAAC_IID_IFACE_MAX ||
        (!network_id && network_id_length) || network_id_length > AETHER_SLAAC_IID_NETWORK_MAX ||
        !iid) return false;

    for (size_t i = 0; i < sizeof(domain); ++i) input[used++] = domain[i];
    for (size_t i = 0; i < 8u; ++i) input[used++] = prefix[i];
    uint8_t length[2];
    put16(length, net_iface_length);
    input[used++] = length[0]; input[used++] = length[1];
    for (size_t i = 0; i < net_iface_length; ++i) input[used++] = net_iface[i];
    put16(length, network_id_length);
    input[used++] = length[0]; input[used++] = length[1];
    for (size_t i = 0; i < network_id_length; ++i) input[used++] = network_id[i];
    uint8_t counter[4];
    put32(counter, dad_counter);
    for (size_t i = 0; i < sizeof(counter); ++i) input[used++] = counter[i];

    bool ok = aether_hmac_sha256(secret, secret_length, input, used, digest);
    if (ok) for (size_t i = 0; i < AETHER_SLAAC_IID_BYTES; ++i)
        iid[i] = digest[AETHER_SHA256_SIZE - AETHER_SLAAC_IID_BYTES + i];
    aether_crypto_clear(input, sizeof(input));
    aether_crypto_clear(digest, sizeof(digest));
    aether_crypto_clear(counter, sizeof(counter));
    return ok;
}

bool aether_slaac_iid_retry(const uint8_t *secret, size_t secret_length,
    const uint8_t prefix[8], const uint8_t *net_iface, size_t net_iface_length,
    const uint8_t *network_id, size_t network_id_length, uint32_t *dad_counter,
    uint8_t iid[AETHER_SLAAC_IID_BYTES]) {
    if (!dad_counter || *dad_counter >= AETHER_SLAAC_IID_ATTEMPTS - 1u) return false;
    uint32_t next = *dad_counter + 1u;
    if (!aether_slaac_stable_iid(secret, secret_length, prefix, net_iface,
            net_iface_length, network_id, network_id_length, next, iid)) return false;
    *dad_counter = next;
    return true;
}
