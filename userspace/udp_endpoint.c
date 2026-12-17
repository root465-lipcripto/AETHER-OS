#include "udp_endpoint.h"
#include "include/aether.h"
#include "include/udp_protocol.h"

uint16_t aether_udp_port(const struct aether_udp_endpoints *endpoints, uint64_t owner) {
    if (!endpoints || !owner) return 0;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i)
        if (endpoints->slots[i].owner == owner) return endpoints->slots[i].port;
    return 0;
}
unsigned aether_udp_bind(struct aether_udp_endpoints *endpoints, uint64_t owner, uint16_t port) {
    if (!endpoints || !owner || !port || aether_call1(AETHER_SYS_IPC_PEER_ALIVE, owner) != 1)
        return AETHER_UDP_INVALID;
    if (aether_udp_port(endpoints, owner)) return AETHER_UDP_BUSY;
    int free_slot = -1;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i) {
        struct aether_udp_binding *b = &endpoints->slots[i];
        if (b->owner && aether_call1(AETHER_SYS_IPC_PEER_ALIVE, b->owner) != 1) b->owner = 0;
        if (b->owner && b->port == port) return AETHER_UDP_BUSY;
        if (!b->owner && free_slot < 0) free_slot = (int)i;
    }
    if (free_slot < 0) return AETHER_UDP_BUSY;
    endpoints->slots[free_slot] = (struct aether_udp_binding){owner, port};
    return AETHER_UDP_OK;
}
unsigned aether_udp_close(struct aether_udp_endpoints *endpoints, uint64_t owner) {
    if (!endpoints || !owner) return AETHER_UDP_INVALID;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i) {
        if (endpoints->slots[i].owner == owner) {
            endpoints->slots[i].owner = 0;
            return AETHER_UDP_OK;
        }
    }
    return AETHER_UDP_INVALID;
}
void aether_udp_deliver(struct aether_udp_endpoints *endpoints, const struct aether_udp_packet *packet) {
    if (!endpoints || !packet || packet->length > AETHER_UDP_IPC_PAYLOAD_MAX) return;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i) {
        struct aether_udp_binding *b = &endpoints->slots[i];
        if (!b->owner || b->port != packet->destination_port) continue;
        uint8_t message[21 + AETHER_UDP_IPC_PAYLOAD_MAX];
        message[0] = AETHER_UDP_DATAGRAM;
        for (unsigned n = 0; n < 16; ++n) message[n + 1] = packet->source[n];
        message[17] = (uint8_t)(packet->source_port >> 8); message[18] = (uint8_t)packet->source_port;
        message[19] = (uint8_t)(packet->destination_port >> 8); message[20] = (uint8_t)packet->destination_port;
        for (size_t n = 0; n < packet->length; ++n) message[21 + n] = packet->payload[n];
        int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, b->owner, (uintptr_t)message, 21 + packet->length);
        if (sent == -AETHER_EBADF) b->owner = 0;
        return; /* A full mailbox drops this datagram, as UDP permits. */
    }
}
