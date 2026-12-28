#ifndef AETHER_DHCP4_H
#define AETHER_DHCP4_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_DHCP4_DNS_MAX 4u
#define AETHER_DHCP4_TICKS_PER_SECOND 100u
#define AETHER_DHCP4_MESSAGE_MAX 300u

struct aether_dhcp4_config {
    uint8_t address[4];
    uint8_t netmask[4];
    uint8_t server[4];
    uint8_t router[4];
    uint8_t dns[AETHER_DHCP4_DNS_MAX][4];
    uint8_t dns_count;
    uint32_t lease_seconds;
    uint32_t renew_seconds;
    uint32_t rebind_seconds;
};

enum aether_dhcp4_phase {
    AETHER_DHCP4_IDLE,
    AETHER_DHCP4_DISCOVERING,
    AETHER_DHCP4_REQUESTING,
    AETHER_DHCP4_BOUND,
    AETHER_DHCP4_RENEWING,
    AETHER_DHCP4_REBINDING,
    AETHER_DHCP4_DECLINING
};

struct aether_dhcp4_client {
    enum aether_dhcp4_phase phase;
    uint32_t transaction_id;
    uint64_t exchange_started;
    uint64_t next_transmission;
    uint64_t lease_expires;
    uint64_t renew_at;
    uint64_t rebind_at;
    uint32_t retransmission_ticks;
    unsigned transmissions;
    struct aether_dhcp4_config offer;
    struct aether_dhcp4_config config;
};

void aether_dhcp4_start(struct aether_dhcp4_client *client, uint32_t transaction_id,
                        uint64_t now);
/* Rejects the current offered address and schedules a fresh discovery after
 * the RFC-required cooldown. The caller must have detected an address conflict. */
void aether_dhcp4_client_decline(struct aether_dhcp4_client *client, uint64_t now);
/* Emits one due DHCP message, or zero while waiting. A fresh transaction ID
 * is consumed when entering renewal, rebinding or restarting after expiry. */
size_t aether_dhcp4_client_tick(struct aether_dhcp4_client *client,
                                const uint8_t mac[6], uint64_t now,
                                uint32_t next_transaction_id,
                                uint8_t *message, size_t capacity);
/* Accepts only a response matching the active transaction and client hardware ID. */
bool aether_dhcp4_client_receive(struct aether_dhcp4_client *client,
                                 const uint8_t mac[6], const uint8_t *message,
                                 size_t length, uint32_t next_transaction_id,
                                 uint64_t now);

#endif
