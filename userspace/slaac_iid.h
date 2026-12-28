#ifndef AETHER_SLAAC_IID_H
#define AETHER_SLAAC_IID_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_SLAAC_IID_SECRET_MIN 16u
#define AETHER_SLAAC_IID_BYTES 8u
#define AETHER_SLAAC_IID_IFACE_MAX 64u
#define AETHER_SLAAC_IID_NETWORK_MAX 128u
#define AETHER_SLAAC_IID_ATTEMPTS 3u

/* RFC 7217 F() for a /64 SLAAC prefix. The secret is never retained. */
bool aether_slaac_stable_iid(const uint8_t *secret, size_t secret_length,
    const uint8_t prefix[8], const uint8_t *net_iface, size_t net_iface_length,
    const uint8_t *network_id, size_t network_id_length, uint32_t dad_counter,
    uint8_t iid[AETHER_SLAAC_IID_BYTES]);

/* Move from the current DAD counter to the next bounded candidate. */
bool aether_slaac_iid_retry(const uint8_t *secret, size_t secret_length,
    const uint8_t prefix[8], const uint8_t *net_iface, size_t net_iface_length,
    const uint8_t *network_id, size_t network_id_length, uint32_t *dad_counter,
    uint8_t iid[AETHER_SLAAC_IID_BYTES]);
#endif
