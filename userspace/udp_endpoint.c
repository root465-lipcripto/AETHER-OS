#include "udp_endpoint.h"
#include "ipv6_neighbor.h"
#include "include/aether.h"

static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static uint16_t read16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void write16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static struct aether_udp_binding *binding(struct aether_udp_endpoints *e, uint64_t owner) {
    if (!e || !owner) return 0;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i)
        if (e->slots[i].owner == owner) return &e->slots[i];
    return 0;
}
uint16_t aether_udp_port(const struct aether_udp_endpoints *e, uint64_t owner) {
    if (!e || !owner) return 0;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i)
        if (e->slots[i].owner == owner) return e->slots[i].port;
    return 0;
}
unsigned aether_udp_bind(struct aether_udp_endpoints *e, uint64_t owner, uint16_t port) {
    if (!e || !owner || !port || aether_call1(AETHER_SYS_IPC_PEER_ALIVE, owner) != 1)
        return AETHER_UDP_INVALID;
    if (binding(e, owner)) return AETHER_UDP_BUSY;
    struct aether_udp_binding *free_slot = 0;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i) {
        struct aether_udp_binding *b = &e->slots[i];
        if (b->owner && aether_call1(AETHER_SYS_IPC_PEER_ALIVE, b->owner) != 1) b->owner = 0;
        if (b->owner && b->port == port) return AETHER_UDP_BUSY;
        if (!b->owner && !free_slot) free_slot = b;
    }
    if (!free_slot) return AETHER_UDP_BUSY;
    free_slot->owner = owner;
    free_slot->port = port;
    free_slot->queued = free_slot->tx_active = false;
    free_slot->rx_head = free_slot->rx_count = 0;
    return AETHER_UDP_OK;
}
unsigned aether_udp_close(struct aether_udp_endpoints *e, uint64_t owner) {
    struct aether_udp_binding *b = binding(e, owner);
    if (!b) return AETHER_UDP_INVALID;
    b->owner = 0;
    return AETHER_UDP_OK;
}
void aether_udp_deliver(struct aether_udp_endpoints *e, const struct aether_udp_packet *p) {
    if (!e || !p || p->length > AETHER_UDP_QUEUED_MAX) return;
    for (unsigned i = 0; i < AETHER_UDP_ENDPOINTS; ++i) {
        struct aether_udp_binding *b = &e->slots[i];
        if (!b->owner || b->port != p->destination_port) continue;
        if (b->queued) {
            if (b->rx_count == AETHER_UDP_RX_QUEUE_CAPACITY) return;
            unsigned tail = (b->rx_head + b->rx_count) % AETHER_UDP_RX_QUEUE_CAPACITY;
            struct aether_udp_received *rx = &b->rx[tail];
            copy(rx->source, p->source, 16);
            copy(rx->data, p->payload, p->length);
            rx->port = p->source_port;
            rx->length = (uint16_t)p->length;
            ++b->rx_count;
            return;
        }
        if (p->length > AETHER_UDP_IPC_PAYLOAD_MAX) return;
        uint8_t message[21 + AETHER_UDP_IPC_PAYLOAD_MAX];
        message[0] = AETHER_UDP_DATAGRAM;
        copy(message + 1, p->source, 16);
        write16(message + 17, p->source_port);
        write16(message + 19, p->destination_port);
        copy(message + 21, p->payload, p->length);
        int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, b->owner, (uintptr_t)message, 21 + p->length);
        if (sent == -AETHER_EBADF) b->owner = 0;
        return;
    }
}
size_t aether_udp_command(struct aether_udp_endpoints *e, uint64_t owner,
                          const uint8_t *m, size_t size, uint64_t now,
                          uint8_t reply[64], struct aether_udp_outgoing *udp, bool *commit) {
    *commit = false;
    if (!size) return 0;
    uint8_t op = m[0];
    reply[0] = (uint8_t)(op + 1);
    reply[1] = AETHER_UDP_INVALID;
    size_t result = 2;
    struct aether_udp_binding *b = binding(e, owner);
    struct aether_udp_received *rx = b && b->rx_count ? &b->rx[b->rx_head] : 0;
    if (b && b->tx_active && now - b->tx_started >= 30u * AETHER_CLOCK_HZ) b->tx_active = false;
    if (op == AETHER_UDP_BIND_QUEUED && size == 3) {
        reply[1] = (uint8_t)aether_udp_bind(e, owner, read16(m + 1));
        if (reply[1] == AETHER_UDP_OK) binding(e, owner)->queued = true;
    } else if (b && b->queued) {
        if (op == AETHER_UDP_BEGIN && size == 21) {
            uint16_t length = read16(m + 19);
            if (b->tx_active) reply[1] = AETHER_UDP_BUSY;
            else if (length > AETHER_UDP_QUEUED_MAX) reply[1] = AETHER_UDP_TOO_LARGE;
            else if (!read16(m + 17) || !aether_ipv6_unicast(m + 1)) reply[1] = AETHER_UDP_INVALID;
            else {
                copy(b->tx_destination, m + 1, 16);
                b->tx_port = read16(m + 17);
                b->tx_length = length;
                b->tx_written = 0;
                b->tx_started = now;
                b->tx_active = true;
                reply[1] = AETHER_UDP_OK;
            }
        } else if (op == AETHER_UDP_CHUNK && size >= 4 && size <= 64 && b->tx_active) {
            size_t offset = read16(m + 1), count = size - 3;
            if (offset != b->tx_written || count > (size_t)(b->tx_length - b->tx_written))
                reply[1] = AETHER_UDP_OFFSET;
            else {
                copy(b->tx_data + offset, m + 3, count);
                b->tx_written += (uint16_t)count;
                reply[1] = AETHER_UDP_OK;
            }
        } else if (op == AETHER_UDP_COMMIT && size == 1 && b->tx_active) {
            if (b->tx_written != b->tx_length) reply[1] = AETHER_UDP_INCOMPLETE;
            else {
                udp->source_port = b->port;
                udp->destination_port = b->tx_port;
                udp->length = b->tx_length;
                copy(udp->destination, b->tx_destination, 16);
                copy(udp->payload, b->tx_data, b->tx_length);
                b->tx_active = false;
                reply[1] = AETHER_UDP_OK;
                *commit = true;
            }
        } else if (op == AETHER_UDP_CANCEL && size == 1) {
            reply[1] = b->tx_active ? AETHER_UDP_OK : AETHER_UDP_EMPTY;
            b->tx_active = false;
        } else if (op == AETHER_UDP_RECV && size == 1) {
            reply[1] = rx ? AETHER_UDP_OK : AETHER_UDP_EMPTY;
            if (rx) {
                copy(reply + 2, rx->source, 16);
                write16(reply + 18, rx->port);
                write16(reply + 20, b->port);
                write16(reply + 22, rx->length);
                result = 24;
            }
        } else if (op == AETHER_UDP_READ && size == 3) {
            uint16_t offset = read16(m + 1);
            if (!rx) reply[1] = AETHER_UDP_EMPTY;
            else if (offset > rx->length) reply[1] = AETHER_UDP_OFFSET;
            else {
                size_t count = rx->length - offset;
                if (count > AETHER_UDP_READ_MAX) count = AETHER_UDP_READ_MAX;
                reply[1] = AETHER_UDP_OK;
                write16(reply + 2, offset);
                copy(reply + 4, rx->data + offset, count);
                result = 4 + count;
            }
        } else if (op == AETHER_UDP_RELEASE && size == 1) {
            reply[1] = rx ? AETHER_UDP_OK : AETHER_UDP_EMPTY;
            if (rx) {
                b->rx_head = (uint8_t)((b->rx_head + 1) % AETHER_UDP_RX_QUEUE_CAPACITY);
                --b->rx_count;
            }
        }
    }
    return result;
}
