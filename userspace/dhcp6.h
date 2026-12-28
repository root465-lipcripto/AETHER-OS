#ifndef AETHER_DHCP6_H
#define AETHER_DHCP6_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_DHCP6_DUID_MAX 128u
#define AETHER_DHCP6_DNS_MAX 8u
#define AETHER_DHCP6_SEARCH_MAX 6u
#define AETHER_DHCP6_NAME_MAX 253u
#define AETHER_DHCP6_TICKS_PER_SECOND 100u

struct aether_dhcp6_offer {
    uint8_t server_id[AETHER_DHCP6_DUID_MAX];
    uint8_t server_id_length;
    uint8_t address[16];
    uint32_t t1_seconds, t2_seconds;
    uint32_t preferred_seconds, valid_seconds;
    bool has_address;
};

struct aether_dhcp6_config {
    struct aether_dhcp6_offer offer;
    uint8_t dns[AETHER_DHCP6_DNS_MAX][16];
    unsigned dns_count;
    char search[AETHER_DHCP6_SEARCH_MAX][AETHER_DHCP6_NAME_MAX + 1];
    uint8_t search_length[AETHER_DHCP6_SEARCH_MAX];
    unsigned search_count;
};

enum aether_dhcp6_phase {
    AETHER_DHCP6_IDLE, AETHER_DHCP6_SOLICITING, AETHER_DHCP6_REQUESTING,
    AETHER_DHCP6_INFORMATION, AETHER_DHCP6_BOUND, AETHER_DHCP6_INFORMED,
    AETHER_DHCP6_RENEWING, AETHER_DHCP6_REBINDING
};
struct aether_dhcp6_client {
    enum aether_dhcp6_phase phase;
    uint32_t transaction_id, iaid;
    uint32_t config_generation;
    uint64_t exchange_started, next_transmission;
    uint64_t lease_expires, renew_at, rebind_at;
    uint32_t retransmission_ticks;
    unsigned transmissions;
    bool managed, other;
    struct aether_dhcp6_offer offer;
    struct aether_dhcp6_config config;
};

/* DHCPv6 transaction IDs are 24-bit values. All builders return zero on error. */
size_t aether_dhcp6_solicit(const uint8_t mac[6], uint32_t transaction_id,
    uint32_t iaid, uint16_t elapsed_hundredths, uint8_t *message, size_t capacity);
size_t aether_dhcp6_request(const uint8_t mac[6], uint32_t transaction_id,
    uint32_t iaid, uint16_t elapsed_hundredths, const struct aether_dhcp6_offer *offer,
    uint8_t *message, size_t capacity);
size_t aether_dhcp6_renew(const uint8_t mac[6], uint32_t transaction_id,
    uint32_t iaid, uint16_t elapsed_hundredths, const struct aether_dhcp6_offer *lease,
    uint8_t *message, size_t capacity);
size_t aether_dhcp6_rebind(const uint8_t mac[6], uint32_t transaction_id,
    uint32_t iaid, uint16_t elapsed_hundredths, const struct aether_dhcp6_offer *lease,
    uint8_t *message, size_t capacity);
size_t aether_dhcp6_information_request(const uint8_t mac[6], uint32_t transaction_id,
    uint16_t elapsed_hundredths, uint8_t *message, size_t capacity);

bool aether_dhcp6_parse_advertise(const uint8_t *message, size_t length,
    uint32_t transaction_id, const uint8_t mac[6], uint32_t iaid,
    struct aether_dhcp6_offer *offer);
bool aether_dhcp6_parse_reply(const uint8_t *message, size_t length,
    uint32_t transaction_id, const uint8_t mac[6], uint32_t iaid,
    const uint8_t *server_id, size_t server_id_length, bool require_address,
    struct aether_dhcp6_config *config);
void aether_dhcp6_client_start(struct aether_dhcp6_client *client, const uint8_t mac[6],
    uint32_t iaid, uint32_t transaction_id, bool managed, bool other, uint64_t now);
size_t aether_dhcp6_client_tick(struct aether_dhcp6_client *client, const uint8_t mac[6],
    uint64_t now, uint16_t random_sample, uint8_t *message, size_t capacity);
/* Returns true only when a valid response advances the client or installs config. */
bool aether_dhcp6_client_receive(struct aether_dhcp6_client *client, const uint8_t mac[6],
    const uint8_t *message, size_t length, uint32_t next_transaction_id, uint64_t now);
#endif
