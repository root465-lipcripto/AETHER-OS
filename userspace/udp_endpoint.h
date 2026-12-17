#ifndef AETHER_UDP_ENDPOINT_H
#define AETHER_UDP_ENDPOINT_H
#include "ipv6_udp.h"
#include "include/udp_protocol.h"
#define AETHER_UDP_ENDPOINTS 8u
struct aether_udp_received {
    uint16_t port, length;
    uint8_t source[16], data[AETHER_UDP_QUEUED_MAX];
};
struct aether_udp_binding {
    uint64_t owner, tx_started;
    uint16_t port, tx_port, tx_length, tx_written;
    bool queued, tx_active;
    uint8_t rx_head, rx_count;
    uint8_t tx_destination[16], tx_data[AETHER_UDP_QUEUED_MAX];
    struct aether_udp_received rx[AETHER_UDP_RX_QUEUE_CAPACITY];
};
struct aether_udp_endpoints { struct aether_udp_binding slots[AETHER_UDP_ENDPOINTS]; };
struct aether_udp_outgoing {
    uint8_t source[16], destination[16], payload[AETHER_UDP_QUEUED_MAX];
    uint16_t source_port, destination_port;
    size_t length;
};
unsigned aether_udp_bind(struct aether_udp_endpoints *endpoints, uint64_t owner, uint16_t port);
unsigned aether_udp_close(struct aether_udp_endpoints *endpoints, uint64_t owner);
uint16_t aether_udp_port(const struct aether_udp_endpoints *endpoints, uint64_t owner);
void aether_udp_deliver(struct aether_udp_endpoints *endpoints, const struct aether_udp_packet *packet);
/* Returns a reply length. A successful commit asks the caller to transmit udp. */
size_t aether_udp_command(struct aether_udp_endpoints *endpoints, uint64_t owner,
                          const uint8_t *message, size_t size, uint64_t now,
                          uint8_t reply[64], struct aether_udp_outgoing *udp, bool *commit);
#endif
