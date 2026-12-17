#ifndef AETHER_UDP_ENDPOINT_H
#define AETHER_UDP_ENDPOINT_H
#include "ipv6_udp.h"
#define AETHER_UDP_ENDPOINTS 8u
struct aether_udp_binding { uint64_t owner; uint16_t port; };
struct aether_udp_endpoints { struct aether_udp_binding slots[AETHER_UDP_ENDPOINTS]; };
struct aether_udp_outgoing {
    uint8_t source[16], destination[16], payload[AETHER_UDP_IPC_PAYLOAD_MAX];
    uint16_t source_port, destination_port;
    size_t length;
};
unsigned aether_udp_bind(struct aether_udp_endpoints *endpoints, uint64_t owner, uint16_t port);
unsigned aether_udp_close(struct aether_udp_endpoints *endpoints, uint64_t owner);
uint16_t aether_udp_port(const struct aether_udp_endpoints *endpoints, uint64_t owner);
void aether_udp_deliver(struct aether_udp_endpoints *endpoints, const struct aether_udp_packet *packet);
#endif
