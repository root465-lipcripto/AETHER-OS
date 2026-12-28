#ifndef AETHER_IPV6_SLAAC_H
#define AETHER_IPV6_SLAAC_H
#include "ipv6_router.h"
#define AETHER_SLAAC_COUNT 8u
#define AETHER_SLAAC_DAD_TICKS 100u
#define AETHER_SLAAC_DAD_ATTEMPTS 3u
enum aether_slaac_state {
    AETHER_SLAAC_EMPTY, AETHER_SLAAC_TENTATIVE, AETHER_SLAAC_PREFERRED,
    AETHER_SLAAC_DEPRECATED, AETHER_SLAAC_DUPLICATE
};
struct aether_slaac_address {
    uint8_t address[16];
    uint8_t prefix[8];
    enum aether_slaac_state state;
    uint64_t valid_since, preferred_since, dad_since;
    uint32_t valid_seconds, preferred_seconds, dad_counter;
    bool dad_sent, dhcp_owned;
};
struct aether_slaac { struct aether_slaac_address addresses[AETHER_SLAAC_COUNT]; };
typedef bool (*aether_slaac_iid_fn)(void *context, const uint8_t prefix[8],
                                     uint32_t dad_counter, uint8_t iid[8]);
/* Call only after the RA has passed aether_router_advertisement validation. */
void aether_slaac_advertisement(struct aether_slaac *state, const uint8_t *frame, size_t length,
                                 const uint8_t link_local[16], uint64_t now);
void aether_slaac_advertisement_iid(struct aether_slaac *state, const uint8_t *frame,
    size_t length, aether_slaac_iid_fn derive, void *context, uint64_t now);
/* Return the number of duplicate SLAAC addresses moved to a new tentative IID. */
unsigned aether_slaac_retry_duplicates(struct aether_slaac *state,
    aether_slaac_iid_fn derive, void *context);
void aether_slaac_tick(struct aether_slaac *state, uint64_t now);
size_t aether_slaac_probe(struct aether_slaac *state, const uint8_t mac[6], uint64_t now,
                            uint8_t *frame, size_t capacity);
void aether_slaac_receive(struct aether_slaac *state, const uint8_t *frame, size_t length,
                           const uint8_t mac[6]);
/* Install or refresh one DHCPv6 IA_NA address; a zero valid lifetime removes it. */
bool aether_slaac_dhcp_address(struct aether_slaac *state, const uint8_t address[16],
                                uint32_t preferred_seconds, uint32_t valid_seconds,
                                uint64_t now);
uint32_t aether_slaac_remaining(uint32_t seconds, uint64_t since, uint64_t now);
#endif
