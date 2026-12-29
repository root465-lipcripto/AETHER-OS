#include "ipv4_udp_endpoint.h"
#include "include/aether.h"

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
        packet->length > AETHER_IPV4_UDP_QUEUED_MAX || (!packet->payload && packet->length)) return;
    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i) {
        struct aether_ipv4_udp_binding *slot = &endpoints->slots[i];
        if (!slot->owner || slot->port != packet->destination_port ||
            (!slot->queued && packet->length > AETHER_IPV4_UDP_PAYLOAD_MAX) ||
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

static uint16_t read16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void write16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

size_t aether_ipv4_udp_command(struct aether_ipv4_udp_endpoints *e, uint64_t owner,
                               const uint8_t *m, size_t size, uint64_t now,
                               uint8_t reply[64], struct aether_ipv4_udp_outgoing *udp,
                               bool *commit) {
    *commit = false;
    if (!m || !size) return 0;
    uint8_t op = m[0];
    reply[0] = (uint8_t)(op + 1);
    reply[1] = AETHER_UDP_INVALID;
    size_t result = 2;
    struct aether_ipv4_udp_binding *b = binding(e, owner);
    struct aether_ipv4_udp_received *rx = b && b->count ? &b->rx[b->head] : 0;
    if (b && b->tx_active && now - b->tx_started >= 30u * AETHER_CLOCK_HZ) b->tx_active = false;
    if (op == AETHER_IPV4_UDP_BIND_QUEUED && size == 3) {
        reply[1] = (uint8_t)aether_ipv4_udp_bind(e, owner, read16(m + 1));
        if (reply[1] == AETHER_UDP_OK) binding(e, owner)->queued = true;
    } else if (b && b->queued) {
        if (op == AETHER_IPV4_UDP_BEGIN && size == 9) {
            uint16_t length = read16(m + 7);
            if (b->tx_active) reply[1] = AETHER_UDP_BUSY;
            else if (length > AETHER_IPV4_UDP_QUEUED_MAX) reply[1] = AETHER_UDP_TOO_LARGE;
            else if (!read16(m + 5)) reply[1] = AETHER_UDP_INVALID;
            else {
                for (unsigned i = 0; i < 4; ++i) b->tx_destination[i] = m[1 + i];
                b->tx_port = read16(m + 5); b->tx_length = length; b->tx_written = 0;
                b->tx_started = now; b->tx_active = true; reply[1] = AETHER_UDP_OK;
            }
        } else if (op == AETHER_IPV4_UDP_CHUNK && size >= 4 && size <= 64 && b->tx_active) {
            size_t offset = read16(m + 1), count = size - 3;
            if (offset != b->tx_written || count > (size_t)(b->tx_length - b->tx_written))
                reply[1] = AETHER_UDP_OFFSET;
            else { for (size_t i = 0; i < count; ++i) b->tx_data[offset + i] = m[3 + i];
                b->tx_written += (uint16_t)count; reply[1] = AETHER_UDP_OK; }
        } else if (op == AETHER_IPV4_UDP_COMMIT && size == 1 && b->tx_active) {
            if (b->tx_written != b->tx_length) reply[1] = AETHER_UDP_INCOMPLETE;
            else {
                udp->source_port = b->port; udp->destination_port = b->tx_port;
                udp->length = b->tx_length;
                for (unsigned i = 0; i < 4; ++i) udp->destination[i] = b->tx_destination[i];
                for (size_t i = 0; i < b->tx_length; ++i) udp->payload[i] = b->tx_data[i];
                b->tx_active = false; reply[1] = AETHER_UDP_OK; *commit = true;
            }
        } else if (op == AETHER_IPV4_UDP_CANCEL && size == 1) {
            reply[1] = b->tx_active ? AETHER_UDP_OK : AETHER_UDP_EMPTY; b->tx_active = false;
        } else if (op == AETHER_IPV4_UDP_RECV && size == 1) {
            reply[1] = rx ? AETHER_UDP_OK : AETHER_UDP_EMPTY;
            if (rx) { for (unsigned i = 0; i < 4; ++i) reply[2 + i] = rx->source[i];
                write16(reply + 6, rx->source_port); write16(reply + 8, rx->destination_port);
                write16(reply + 10, rx->length); result = 12; }
        } else if (op == AETHER_IPV4_UDP_READ && size == 3) {
            uint16_t offset = read16(m + 1);
            if (!rx) reply[1] = AETHER_UDP_EMPTY;
            else if (offset > rx->length) reply[1] = AETHER_UDP_OFFSET;
            else { size_t count = rx->length - offset; if (count > AETHER_UDP_READ_MAX) count = AETHER_UDP_READ_MAX;
                reply[1] = AETHER_UDP_OK; write16(reply + 2, offset);
                for (size_t i = 0; i < count; ++i) reply[4 + i] = rx->data[offset + i];
                result = 4 + count; }
        } else if (op == AETHER_IPV4_UDP_RELEASE && size == 1) {
            reply[1] = rx ? AETHER_UDP_OK : AETHER_UDP_EMPTY;
            if (rx) { b->head = (uint8_t)((b->head + 1) % AETHER_IPV4_UDP_RX_CAPACITY); --b->count; }
        }
    }
    return result;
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
