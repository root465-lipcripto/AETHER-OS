#include "tcp_service.h"
#include "siphash.h"
#include "include/aether.h"
#include "include/tcp_protocol.h"
#include "ipv6_neighbor.h"

#define TCP_SLOTS 4u
#define TCP_TIME_WAIT_SLOTS 32u
#define TCP_RESET_SLOTS 4u
#define TCP_PMTU_SLOTS 8u
#define TCP_PMTU_AGE_TICKS 60000u
struct tcp_slot {
    uint64_t owner, probe_at, detached_at;
    uint16_t local_port, peer_port;
    uint8_t local[16], peer[16], probe_hop[16];
    unsigned probes;
    bool used, urgent_event_pending, urgent_event_active;
    uint16_t urgent_event_offset;
    struct aether_tcp_stream stream;
};
static struct tcp_slot slots[TCP_SLOTS];
struct time_wait_entry {
    uint64_t since, probe_at, ts_recent_at;
    uint32_t sequence, acknowledgement, ts_offset, ts_recent;
    uint16_t local_port, peer_port, window;
    uint8_t local[16], peer[16], probe_hop[16];
    unsigned probes;
    bool used, ack_pending, timestamps;
};
static struct time_wait_entry time_wait[TCP_TIME_WAIT_SLOTS];
struct reset_entry {
    uint64_t probe_at;
    uint32_t sequence, acknowledgement;
    uint16_t local_port, peer_port;
    uint8_t local[16], peer[16], probe_hop[16];
    unsigned probes;
    uint8_t flags;
    bool used;
};
static struct reset_entry resets[TCP_RESET_SLOTS];
struct pmtu_entry { uint8_t destination[16]; uint32_t mtu; uint64_t updated; bool used; };
static struct pmtu_entry pmtu_entries[TCP_PMTU_SLOTS];
static unsigned next_slot;
static void cancel_resets(uint16_t local_port) {
    for (unsigned i = 0; i < TCP_RESET_SLOTS; ++i)
        if (resets[i].used && resets[i].local_port == local_port) resets[i].used = false;
}
static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static uint32_t pmtu_for(const uint8_t destination[16], uint32_t interface_mtu, uint64_t now) {
    for (unsigned i = 0; i < TCP_PMTU_SLOTS; ++i) {
        struct pmtu_entry *entry = &pmtu_entries[i];
        if (!entry->used) continue;
        if (now < entry->updated || now - entry->updated >= TCP_PMTU_AGE_TICKS) {
            entry->used = false;
            continue;
        }
        if (equal(entry->destination, destination, 16))
            return entry->mtu < interface_mtu ? entry->mtu : interface_mtu;
    }
    return interface_mtu;
}
static void pmtu_remember(const uint8_t destination[16], uint32_t mtu, uint64_t now) {
    unsigned selected = 0;
    for (unsigned i = 0; i < TCP_PMTU_SLOTS; ++i) {
        if (pmtu_entries[i].used && equal(pmtu_entries[i].destination, destination, 16)) {
            selected = i; break;
        }
        if (!pmtu_entries[i].used) { selected = i; break; }
        if (pmtu_entries[i].updated < pmtu_entries[selected].updated) selected = i;
    }
    struct pmtu_entry *entry = &pmtu_entries[selected];
    copy(entry->destination, destination, 16);
    entry->mtu = mtu; entry->updated = now; entry->used = true;
}
static void capture_urgent_state(struct tcp_slot *slot) {
    uint16_t offset = 0;
    bool active = aether_tcp_urgent_offset(&slot->stream, &offset);
    if (active != slot->urgent_event_active ||
        (active && offset != slot->urgent_event_offset)) {
        slot->urgent_event_pending = true;
        slot->urgent_event_active = active;
        slot->urgent_event_offset = offset;
    }
}
static uint8_t sequence_key[16];
static bool have_sequence_key;
static uint32_t sequence_counter;
static bool sequence_key_ready(void) {
    if (!have_sequence_key)
        have_sequence_key = aether_call2(AETHER_SYS_RANDOM, (uintptr_t)sequence_key, sizeof(sequence_key)) ==
                            (int64_t)sizeof(sequence_key);
    return have_sequence_key;
}
static uint32_t initial_sequence(const uint8_t local[16], const uint8_t peer[16],
                                 uint16_t local_port, uint16_t peer_port, uint64_t now) {
    uint8_t tuple[36];
    copy(tuple, local, 16); copy(tuple + 16, peer, 16);
    put16(tuple + 32, local_port); put16(tuple + 34, peer_port);
    /* A keyed tuple hash plus a clock component follows the ISN construction
       described in RFC 9293. The counter separates opens in the same tick. */
    return (uint32_t)aether_siphash24(sequence_key, tuple, sizeof(tuple)) +
           (uint32_t)(now * 2500u) + sequence_counter++;
}
static struct tcp_slot *owned(uint64_t owner) {
    for (unsigned i = 0; owner && i < TCP_SLOTS; ++i)
        if (slots[i].used && slots[i].owner == owner) return &slots[i];
    return 0;
}
static bool terminal(enum aether_tcp_state state) {
    return state == AETHER_TCP_CLOSED || state == AETHER_TCP_FAILED;
}
static bool save_time_wait(struct tcp_slot *slot, uint64_t now) {
    struct aether_tcp_stream *s = &slot->stream;
    for (unsigned i = 0; i < TCP_TIME_WAIT_SLOTS; ++i) {
        struct time_wait_entry *w = &time_wait[i];
        if (w->used && now - w->since < AETHER_TCP_TIME_WAIT_TICKS) continue;
        w->since = s->time_wait_since; w->sequence = s->snd_nxt;
        w->acknowledgement = s->rcv_nxt;
        w->timestamps = s->timestamps; w->ts_offset = s->ts_offset;
        w->ts_recent = s->ts_recent; w->ts_recent_at = s->ts_recent_at;
        w->window = (uint16_t)(AETHER_TCP_RX_CAPACITY - s->rx_length);
        w->local_port = slot->local_port; w->peer_port = slot->peer_port;
        copy(w->local, slot->local, 16); copy(w->peer, slot->peer, 16);
        w->probes = 0; w->ack_pending = s->ack_pending; w->used = true;
        slot->used = false;
        return true;
    }
    return false;
}
size_t aether_tcp_service_command(uint64_t owner, const uint8_t *m, size_t size,
    const struct aether_router_state *routers, const struct aether_slaac *slaac,
    const uint8_t local[16], uint64_t now, uint8_t reply[64]) {
    if (!m || !size) return 0;
    uint8_t op = m[0];
    reply[0] = op + 1; reply[1] = AETHER_TCP_INVALID;
    struct tcp_slot *slot = owned(owner);
    if ((op == AETHER_TCP_OPEN && size == 21) || (op == AETHER_TCP_LISTEN_REQUEST && size == 3)) {
        uint16_t port = get16(m + 1);
        if (!owner || !port || aether_call1(AETHER_SYS_IPC_PEER_ALIVE, owner) != 1) return 2;
        if (slot) { reply[1] = AETHER_TCP_BUSY; return 2; }
        for (unsigned i = 0; i < TCP_TIME_WAIT_SLOTS; ++i) {
            struct time_wait_entry *w = &time_wait[i];
            if (w->used && now - w->since >= AETHER_TCP_TIME_WAIT_TICKS) w->used = false;
            if (w->used && w->local_port == port) { reply[1] = AETHER_TCP_BUSY; return 2; }
        }
        for (unsigned i = 0; i < TCP_SLOTS; ++i) {
            if (slots[i].used && slots[i].local_port == port) { reply[1] = AETHER_TCP_BUSY; return 2; }
            if (!slots[i].used && !slot) slot = &slots[i];
        }
        if (!slot) { reply[1] = AETHER_TCP_BUSY; return 2; }
        if (!sequence_key_ready()) { reply[1] = AETHER_TCP_NO_ENTROPY; return 2; }
        uint8_t source[16], hop[16];
        if (op == AETHER_TCP_OPEN) {
            if (!get16(m + 19) || !aether_ipv6_unicast(m + 3)) return 2;
            unsigned route = aether_ipv6_route(routers, slaac, local, m + 3, now, source, hop);
            if (route != AETHER_ROUTE_OK) { reply[1] = AETHER_TCP_NO_ROUTE; return 2; }
            copy(slot->local, source, 16); copy(slot->peer, m + 3, 16);
            slot->peer_port = get16(m + 19);
            aether_tcp_open(&slot->stream, initial_sequence(source, slot->peer, port, slot->peer_port, now));
            (void)aether_tcp_set_local_mtu(&slot->stream,
                pmtu_for(slot->peer, routers->mtu, now));
        } else {
            slot->peer_port = 0;
            aether_tcp_listen(&slot->stream, 0);
            (void)aether_tcp_set_local_mtu(&slot->stream, routers->mtu);
        }
        cancel_resets(port);
        slot->owner = owner; slot->local_port = port; slot->used = true; slot->probes = 0;
        slot->urgent_event_pending = false;
        slot->urgent_event_active = false;
        slot->urgent_event_offset = 0;
        reply[1] = AETHER_TCP_OK;
        return 2;
    }
    if (!slot) {
        if (op == AETHER_TCP_STATUS) {
            reply[1] = AETHER_TCP_NO_STREAM;
            reply[2] = AETHER_TCP_CLOSED;
            put16(reply + 3, 0); put16(reply + 5, 0);
            return 7;
        }
        if (op == AETHER_TCP_WRITE || op == AETHER_TCP_WRITE_URGENT) {
            reply[1] = AETHER_TCP_NO_STREAM;
            put16(reply + 2, 0);
            return 4;
        }
        if (op == AETHER_TCP_URGENT) {
            reply[1] = AETHER_TCP_NO_STREAM;
            reply[2] = 0; put16(reply + 3, 0);
            return 5;
        }
        if (op == AETHER_TCP_READ) reply[1] = AETHER_TCP_NO_STREAM;
        return 2;
    }
    struct aether_tcp_stream *s = &slot->stream;
    if (op == AETHER_TCP_ABORT && size == 1) {
        slot->used = false; reply[1] = AETHER_TCP_OK;
        return 2;
    }
    if (op == AETHER_TCP_STATUS && size == 1) {
        reply[1] = AETHER_TCP_OK; reply[2] = (uint8_t)s->state;
        put16(reply + 3, s->rx_length);
        bool writable = (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_CLOSE_WAIT) &&
                        !s->close_requested;
        put16(reply + 5, writable ? AETHER_TCP_TX_CAPACITY - s->tx_length : 0);
        return 7;
    }
    if (op == AETHER_TCP_URGENT && size == 1) {
        uint16_t offset = 0;
        reply[1] = AETHER_TCP_OK;
        reply[2] = aether_tcp_urgent_offset(s, &offset) ? 1u : 0u;
        put16(reply + 3, offset);
        slot->urgent_event_active = reply[2] != 0;
        slot->urgent_event_offset = offset;
        slot->urgent_event_pending = false;
        return 5;
    }
    if (op == AETHER_TCP_WRITE) {
        size_t n = size >= 2 && size <= 64 ? aether_tcp_write(s, m + 1, size - 1) : 0;
        if (size < 2 || size > 64) reply[1] = AETHER_TCP_INVALID;
        else reply[1] = n ? AETHER_TCP_OK : AETHER_TCP_BUSY;
        put16(reply + 2, (unsigned)n);
        return 4;
    }
    if (op == AETHER_TCP_WRITE_URGENT) {
        size_t n = size >= 2 && size <= 64 ? aether_tcp_write_urgent(s, m + 1, size - 1) : 0;
        if (size < 2 || size > 64) reply[1] = AETHER_TCP_INVALID;
        else reply[1] = n ? AETHER_TCP_OK : AETHER_TCP_BUSY;
        put16(reply + 2, (unsigned)n);
        return 4;
    }
    if (op == AETHER_TCP_READ && size == 1) {
        size_t n = aether_tcp_read(s, reply + 2, 62);
        capture_urgent_state(slot);
        reply[1] = n ? AETHER_TCP_OK : s->state == AETHER_TCP_FAILED ? AETHER_TCP_ERROR :
            s->state == AETHER_TCP_CLOSE_WAIT || s->state == AETHER_TCP_CLOSED ||
            s->state == AETHER_TCP_TIME_WAIT ? AETHER_TCP_EOF : AETHER_TCP_EMPTY;
        return 2 + n;
    }
    if (op == AETHER_TCP_CLOSE && size == 1) {
        aether_tcp_close(s); reply[1] = AETHER_TCP_OK;
    } else if (op == AETHER_TCP_RELEASE && size == 1) {
        if (terminal(s->state)) { slot->used = false; reply[1] = AETHER_TCP_OK; }
        else if (s->state == AETHER_TCP_TIME_WAIT) {
            slot->owner = 0; reply[1] = AETHER_TCP_OK;
        } else if (s->close_requested) {
            slot->owner = 0; slot->detached_at = now; reply[1] = AETHER_TCP_OK;
        } else reply[1] = AETHER_TCP_BUSY;
    }
    return 2;
}
static void flush_urgent_event(struct tcp_slot *slot) {
    if (!slot->used || !slot->owner || !slot->urgent_event_pending) return;
    uint8_t message[4] = {AETHER_TCP_URGENT_EVENT, slot->urgent_event_active ? 1u : 0u,
                          (uint8_t)(slot->urgent_event_offset >> 8), (uint8_t)slot->urgent_event_offset};
    int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, slot->owner,
                                (uintptr_t)message, sizeof(message));
    if (sent != -AETHER_EAGAIN) slot->urgent_event_pending = false;
}
size_t aether_tcp_service_tick(const struct aether_router_state *routers,
    const struct aether_slaac *slaac, struct aether_neighbor_cache *cache,
    const uint8_t mac[6], const uint8_t local[16], uint64_t now, uint8_t *frame, size_t capacity) {
    for (unsigned i = 0; i < TCP_SLOTS; ++i) flush_urgent_event(&slots[i]);
    for (unsigned i = 0; i < TCP_RESET_SLOTS; ++i) {
        struct reset_entry *r = &resets[i];
        if (!r->used) continue;
        uint8_t source[16], hop[16], peer[6], local_source[16], local_hop[16];
        if (aether_ipv6_route(routers, slaac, local, r->peer, now, source, hop) != AETHER_ROUTE_OK ||
            aether_ipv6_route(routers, slaac, local, r->local, now, local_source, local_hop) != AETHER_ROUTE_LOCAL) {
            r->used = false; continue;
        }
        if (!aether_neighbor_lookup(cache, hop, now, peer)) {
            if (!r->probes || !equal(r->probe_hop, hop, 16)) {
                copy(r->probe_hop, hop, 16); r->probes = 0;
            }
            if (r->probes && now - r->probe_at < AETHER_NEIGHBOR_RETRY_TICKS) continue;
            if (r->probes >= AETHER_NEIGHBOR_MAX_PROBES) { r->used = false; continue; }
            size_t length = aether_neighbor_solicit(mac, local, hop, frame, capacity);
            if (!length) continue;
            ++r->probes; r->probe_at = now;
            return length;
        }
        struct aether_tcp_segment segment = {.source_port = r->local_port,
            .destination_port = r->peer_port, .sequence = r->sequence,
            .acknowledgement = r->acknowledgement, .flags = r->flags};
        copy(segment.source, r->local, 16); copy(segment.destination, r->peer, 16);
        size_t length = aether_tcp_frame(mac, peer, &segment, routers->hop_limit, frame, capacity);
        if (length) { r->used = false; return length; }
    }
    for (unsigned i = 0; i < TCP_TIME_WAIT_SLOTS; ++i) {
        struct time_wait_entry *w = &time_wait[i];
        if (!w->used) continue;
        if (now - w->since >= AETHER_TCP_TIME_WAIT_TICKS) { w->used = false; continue; }
        if (!w->ack_pending) continue;
        uint8_t source[16], hop[16], peer[6], local_source[16], local_hop[16];
        if (aether_ipv6_route(routers, slaac, local, w->peer, now, source, hop) != AETHER_ROUTE_OK ||
            aether_ipv6_route(routers, slaac, local, w->local, now, local_source, local_hop) != AETHER_ROUTE_LOCAL) {
            w->ack_pending = false; continue;
        }
        if (!aether_neighbor_lookup(cache, hop, now, peer)) {
            if (!w->probes || !equal(w->probe_hop, hop, 16)) {
                copy(w->probe_hop, hop, 16); w->probes = 0;
            }
            if (w->probes && now - w->probe_at < AETHER_NEIGHBOR_RETRY_TICKS) continue;
            if (w->probes >= AETHER_NEIGHBOR_MAX_PROBES) {
                w->ack_pending = false; w->probes = 0; continue;
            }
            size_t length = aether_neighbor_solicit(mac, local, hop, frame, capacity);
            if (!length) continue;
            ++w->probes; w->probe_at = now;
            return length;
        }
        struct aether_tcp_segment segment = {.source_port = w->local_port,
            .destination_port = w->peer_port, .sequence = w->sequence,
            .acknowledgement = w->acknowledgement, .window = w->window, .flags = AETHER_TCP_ACK,
            .timestamp_present = w->timestamps, .ts_value = (uint32_t)now + w->ts_offset,
            .ts_echo = w->ts_recent};
        copy(segment.source, w->local, 16); copy(segment.destination, w->peer, 16);
        size_t length = aether_tcp_frame(mac, peer, &segment, routers->hop_limit, frame, capacity);
        if (length) { w->ack_pending = false; w->probes = 0; return length; }
    }
    for (unsigned n = 0; n < TCP_SLOTS; ++n) {
        unsigned i = (next_slot + n) % TCP_SLOTS;
        struct tcp_slot *slot = &slots[i];
        if (!slot->used) continue;
        struct aether_tcp_stream *s = &slot->stream;
        (void)aether_tcp_set_local_mtu(s,
            pmtu_for(slot->peer, routers->mtu, now));
        if (slot->owner && aether_call1(AETHER_SYS_IPC_PEER_ALIVE, slot->owner) != 1) {
            if (s->state == AETHER_TCP_TIME_WAIT) slot->owner = 0;
            else { slot->used = false; continue; }
        }
        if (!slot->owner && s->state != AETHER_TCP_TIME_WAIT &&
            now - slot->detached_at >= AETHER_TCP_FIN_WAIT_2_TICKS) {
            slot->used = false; continue;
        }
        aether_tcp_expire(s, now);
        if (!slot->owner && terminal(s->state)) { slot->used = false; continue; }
        if (!slot->owner && s->state == AETHER_TCP_TIME_WAIT && !s->ack_pending &&
            save_time_wait(slot, now)) continue;
        if (!aether_tcp_ready(s, now)) continue;
        uint8_t source[16], hop[16], peer[6];
        unsigned route = aether_ipv6_route(routers, slaac, local, slot->peer, now, source, hop);
        uint8_t local_source[16], local_hop[16];
        if (route != AETHER_ROUTE_OK ||
            aether_ipv6_route(routers, slaac, local, slot->local, now, local_source, local_hop) != AETHER_ROUTE_LOCAL) {
            if (s->state != AETHER_TCP_TIME_WAIT) s->state = AETHER_TCP_FAILED;
            continue;
        }
        if (!aether_neighbor_lookup(cache, hop, now, peer)) {
            if (!slot->probes || !equal(slot->probe_hop, hop, 16)) {
                copy(slot->probe_hop, hop, 16); slot->probes = 0;
            }
            if (slot->probes && now - slot->probe_at < AETHER_NEIGHBOR_RETRY_TICKS) continue;
            if (slot->probes >= AETHER_NEIGHBOR_MAX_PROBES) { s->state = AETHER_TCP_FAILED; continue; }
            size_t length = aether_neighbor_solicit(mac, local, hop, frame, capacity);
            if (!length) { s->state = AETHER_TCP_FAILED; continue; }
            ++slot->probes; slot->probe_at = now; next_slot = (i + 1) % TCP_SLOTS;
            return length;
        }
        slot->probes = 0;
        struct aether_tcp_segment segment;
        if (!aether_tcp_poll(s, now, &segment)) continue;
        copy(segment.source, slot->local, 16); copy(segment.destination, slot->peer, 16);
        segment.source_port = slot->local_port; segment.destination_port = slot->peer_port;
        next_slot = (i + 1) % TCP_SLOTS;
        return aether_tcp_frame(mac, peer, &segment, routers->hop_limit, frame, capacity);
    }
    return 0;
}
bool aether_tcp_service_neighbor(struct aether_neighbor_cache *cache, const uint8_t *frame,
    size_t length, const uint8_t mac[6], const uint8_t local[16], uint64_t now) {
    for (unsigned i = 0; i < TCP_RESET_SLOTS; ++i) {
        struct reset_entry *r = &resets[i];
        uint8_t peer[6];
        if (!r->used || !r->probes ||
            !aether_neighbor_advertisement(frame, length, mac, local, r->probe_hop, peer)) continue;
        aether_neighbor_confirm(cache, r->probe_hop, peer, now);
        r->probes = 0;
        return true;
    }
    for (unsigned i = 0; i < TCP_TIME_WAIT_SLOTS; ++i) {
        struct time_wait_entry *w = &time_wait[i];
        uint8_t peer[6];
        if (!w->used || !w->probes ||
            !aether_neighbor_advertisement(frame, length, mac, local, w->probe_hop, peer)) continue;
        aether_neighbor_confirm(cache, w->probe_hop, peer, now);
        w->probes = 0;
        return true;
    }
    for (unsigned i = 0; i < TCP_SLOTS; ++i) {
        struct tcp_slot *slot = &slots[i];
        uint8_t peer[6];
        if (!slot->used || !slot->probes ||
            !aether_neighbor_advertisement(frame, length, mac, local, slot->probe_hop, peer)) continue;
        aether_neighbor_confirm(cache, slot->probe_hop, peer, now);
        slot->probes = 0;
        return true;
    }
    return false;
}
void aether_tcp_service_input(const struct aether_tcp_segment *p,
    const struct aether_router_state *routers, const struct aether_slaac *slaac,
    const uint8_t local[16], uint64_t now) {
    if (!p || !aether_ipv6_unicast(p->source)) return;
    uint8_t source[16], hop[16];
    if (aether_ipv6_route(routers, slaac, local, p->destination, now, source, hop) != AETHER_ROUTE_LOCAL)
        return;
    for (unsigned i = 0; i < TCP_TIME_WAIT_SLOTS; ++i) {
        struct time_wait_entry *w = &time_wait[i];
        if (!w->used || now - w->since >= AETHER_TCP_TIME_WAIT_TICKS ||
            w->local_port != p->destination_port || w->peer_port != p->source_port ||
            !equal(w->local, p->destination, 16) || !equal(w->peer, p->source, 16)) continue;
        if ((p->flags & AETHER_TCP_FIN) && !(p->flags & (AETHER_TCP_SYN | AETHER_TCP_RST)) &&
            p->sequence + (uint32_t)p->length + 1 == w->acknowledgement) {
            if (w->timestamps) {
                if (!p->timestamp_present) return;
                if ((int32_t)(p->ts_value - w->ts_recent) < 0 &&
                    now - w->ts_recent_at < AETHER_TCP_PAWS_IDLE_TICKS) {
                    w->ack_pending = true;
                    return;
                }
                w->ts_recent = p->ts_value; w->ts_recent_at = now;
            }
            w->ack_pending = true; w->since = now;
        }
        return;
    }
    for (unsigned i = 0; i < TCP_SLOTS; ++i) {
        struct tcp_slot *slot = &slots[i];
        if (!slot->used || slot->local_port != p->destination_port) continue;
        if (slot->stream.state == AETHER_TCP_LISTEN) {
            if (!(p->flags & AETHER_TCP_SYN) || (p->flags & (AETHER_TCP_ACK | AETHER_TCP_RST | AETHER_TCP_FIN)) ||
                p->length || aether_ipv6_route(routers, slaac, local, p->source, now, source, hop) != AETHER_ROUTE_OK)
                break;
            copy(slot->local, p->destination, 16); copy(slot->peer, p->source, 16);
            slot->peer_port = p->source_port;
            aether_tcp_listen(&slot->stream, initial_sequence(slot->local, slot->peer,
                                                               slot->local_port, slot->peer_port, now));
            (void)aether_tcp_set_local_mtu(&slot->stream,
                pmtu_for(slot->peer, routers->mtu, now));
        } else if (slot->peer_port != p->source_port || !equal(slot->local, p->destination, 16) ||
                   !equal(slot->peer, p->source, 16)) continue;
        aether_tcp_input(&slot->stream, p, now);
        capture_urgent_state(slot);
        return;
    }
    if (p->flags & AETHER_TCP_RST) return;
    struct reset_entry *r = 0;
    for (unsigned i = 0; i < TCP_RESET_SLOTS; ++i)
        if (!resets[i].used) { r = &resets[i]; break; }
    if (!r) return;
    r->local_port = p->destination_port; r->peer_port = p->source_port;
    copy(r->local, p->destination, 16); copy(r->peer, p->source, 16);
    r->probes = 0; r->probe_at = 0;
    if (p->flags & AETHER_TCP_ACK) {
        r->sequence = p->acknowledgement; r->acknowledgement = 0; r->flags = AETHER_TCP_RST;
    } else {
        r->sequence = 0;
        r->acknowledgement = p->sequence + (uint32_t)p->length +
            ((p->flags & AETHER_TCP_SYN) != 0) + ((p->flags & AETHER_TCP_FIN) != 0);
        r->flags = AETHER_TCP_RST | AETHER_TCP_ACK;
    }
    r->used = true;
}

bool aether_tcp_service_packet_too_big(const struct aether_ipv6_packet_too_big *packet,
    const struct aether_router_state *routers, uint64_t now) {
    if (!packet || !routers) return false;
    bool matched = false;
    uint32_t reported = packet->mtu < 1280u ? 1280u : packet->mtu;
    for (unsigned i = 0; i < TCP_SLOTS; ++i) {
        struct tcp_slot *slot = &slots[i];
        struct aether_tcp_stream *stream = &slot->stream;
        if (!slot->used || slot->stream.state == AETHER_TCP_LISTEN ||
            slot->local_port != packet->source_port || slot->peer_port != packet->destination_port ||
            !equal(slot->local, packet->quoted_source, 16) ||
            !equal(slot->peer, packet->quoted_destination, 16)) continue;
        uint32_t outstanding = stream->snd_nxt - stream->snd_una;
        uint32_t offset = packet->tcp_sequence - stream->snd_una;
        if (!outstanding || offset >= outstanding) continue;
        matched = true;
        uint32_t current = pmtu_for(slot->peer, routers->mtu, now);
        if (reported <= current) pmtu_remember(slot->peer, reported, now);
    }
    return matched;
}
