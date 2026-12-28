#include "ipv4_udp_endpoint.h"

static void copy(uint8_t *destination, const uint8_t *source, size_t length) {
    for (size_t i = 0; i < length; ++i) destination[i] = source[i];
}

static struct aether_ipv4_udp_binding *binding(struct aether_ipv4_udp_endpoints *endpoints,
                                                uint64_t owner) {
    if (!endpoints || !owner) return 0;
    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i)
        if (endpoints->slots[i].owner == owner) return &endpoints->slots[i];
    return 0;
}

unsigned aether_ipv4_udp_bind(struct aether_ipv4_udp_endpoints *endpoints,
                              uint64_t owner, uint16_t port) {
    if (!endpoints || !owner || !port) return AETHER_UDP_INVALID;
    if (binding(endpoints, owner)) return AETHER_UDP_BUSY;
    struct aether_ipv4_udp_binding *free_slot = 0;
    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i) {
        struct aether_ipv4_udp_binding *slot = &endpoints->slots[i];
        if (slot->owner && slot->port == port) return AETHER_UDP_BUSY;
        if (!slot->owner && !free_slot) free_slot = slot;
    }
    if (!free_slot) return AETHER_UDP_BUSY;
    *free_slot = (struct aether_ipv4_udp_binding){.owner = owner, .port = port};
    return AETHER_UDP_OK;
}

unsigned aether_ipv4_udp_close(struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner) {
    struct aether_ipv4_udp_binding *slot = binding(endpoints, owner);
    if (!slot) return AETHER_UDP_INVALID;
    *slot = (struct aether_ipv4_udp_binding){0};
    return AETHER_UDP_OK;
}

uint16_t aether_ipv4_udp_port(const struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner) {
    if (!endpoints || !owner) return 0;
    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i)
        if (endpoints->slots[i].owner == owner) return endpoints->slots[i].port;
    return 0;
}

void aether_ipv4_udp_deliver(struct aether_ipv4_udp_endpoints *endpoints,
                             const struct aether_ipv4_udp_packet *packet) {
    if (!endpoints || !packet || !packet->source_port || !packet->destination_port ||
        packet->length > AETHER_IPV4_UDP_PAYLOAD_MAX || (!packet->payload && packet->length)) return;
    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i) {
        struct aether_ipv4_udp_binding *slot = &endpoints->slots[i];
        if (!slot->owner || slot->port != packet->destination_port ||
            slot->count == AETHER_IPV4_UDP_RX_CAPACITY) continue;
        unsigned tail = (slot->head + slot->count) % AETHER_IPV4_UDP_RX_CAPACITY;
        struct aether_ipv4_udp_received *received = &slot->rx[tail];
        copy(received->source, packet->source, 4);
        received->source_port = packet->source_port;
        received->destination_port = packet->destination_port;
        received->length = (uint16_t)packet->length;
        copy(received->data, packet->payload, packet->length);
        ++slot->count;
        return;
    }
}

bool aether_ipv4_udp_receive(struct aether_ipv4_udp_endpoints *endpoints, uint64_t owner,
                             struct aether_ipv4_udp_received *packet) {
    struct aether_ipv4_udp_binding *slot = binding(endpoints, owner);
    if (!slot || !packet || !slot->count) return false;
    *packet = slot->rx[slot->head];
    slot->head = (uint8_t)((slot->head + 1) % AETHER_IPV4_UDP_RX_CAPACITY);
    --slot->count;
    return true;
}
