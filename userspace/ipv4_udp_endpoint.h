#ifndef AETHER_IPV4_UDP_ENDPOINT_H
#define AETHER_IPV4_UDP_ENDPOINT_H
#include "ipv4_udp.h"
#include "include/ipv4_udp_protocol.h"

#define AETHER_IPV4_UDP_ENDPOINTS 4u

struct aether_ipv4_udp_received {
    uint8_t source[4];
    uint16_t source_port, destination_port, length;
    uint8_t data[AETHER_IPV4_UDP_QUEUED_MAX];
};

struct aether_ipv4_udp_binding {
    uint64_t owner;
    uint16_t port;
    uint8_t head, count;
    bool queued, tx_active;
    uint64_t tx_started;
    uint16_t tx_port, tx_length, tx_written;
    uint8_t tx_destination[4], tx_data[AETHER_IPV4_UDP_QUEUED_MAX];
    struct aether_ipv4_udp_received rx[AETHER_IPV4_UDP_RX_CAPACITY];
};
struct aether_ipv4_udp_outgoing {
    uint8_t destination[4], payload[AETHER_IPV4_UDP_QUEUED_MAX];
    uint16_t source_port, destination_port;
    size_t length;
};

struct aether_ipv4_udp_endpoints {
    struct aether_ipv4_udp_binding slots[AETHER_IPV4_UDP_ENDPOINTS];
};

unsigned aether_ipv4_udp_bind(struct aether_ipv4_udp_endpoints *endpoints,
                              uint64_t owner, uint16_t port);
unsigned aether_ipv4_udp_close(struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner);
uint16_t aether_ipv4_udp_port(const struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner);
void aether_ipv4_udp_deliver(struct aether_ipv4_udp_endpoints *endpoints,
                             const struct aether_ipv4_udp_packet *packet);
bool aether_ipv4_udp_receive(struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner,
                             struct aether_ipv4_udp_received *packet);
size_t aether_ipv4_udp_command(struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner,
                               const uint8_t *message, size_t size, uint64_t now,
                               uint8_t reply[64], struct aether_ipv4_udp_outgoing *udp,
                               bool *commit);

#endif
