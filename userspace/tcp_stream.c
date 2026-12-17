#include "tcp_stream.h"

#define INITIAL_RTO 100u
#define MAX_RTO 6000u
#define MAX_RETRIES 6u
static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
/* TCP sequence comparisons are valid for distances smaller than 2^31. */
static bool after(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
static void reset(struct aether_tcp_stream *s, uint32_t isn, enum aether_tcp_state state) {
    s->state = state;
    s->snd_una = s->snd_nxt = s->flight_seq = isn; s->rcv_nxt = 0;
    s->rto = INITIAL_RTO; s->srtt = s->rttvar = 0;
    s->sent_at = s->time_wait_since = s->state_since = s->last_probe = 0;
    s->peer_window = 65535; s->peer_mss = AETHER_TCP_IPV6_MSS;
    s->flight_length = s->tx_length = s->tx_offset = s->rx_start = s->rx_length = 0;
    s->reorder_head = 0; s->fin_sequence = 0; s->fin_pending = false;
    for (size_t i = 0; i < sizeof(s->present); ++i) s->present[i] = 0;
    s->flight_flags = s->retries = 0;
    s->flight = s->sent = s->ack_pending = s->close_requested = s->have_rtt = false;
}
static void flight(struct aether_tcp_stream *s, uint8_t flags, uint16_t length) {
    s->flight = true; s->sent = false; s->retries = 0;
    s->flight_seq = s->snd_nxt; s->flight_flags = flags; s->flight_length = length;
    s->snd_nxt += length + ((flags & AETHER_TCP_SYN) != 0) + ((flags & AETHER_TCP_FIN) != 0);
}
void aether_tcp_open(struct aether_tcp_stream *s, uint32_t isn) {
    if (!s) return;
    reset(s, isn, AETHER_TCP_SYN_SENT);
    flight(s, AETHER_TCP_SYN, 0);
}
void aether_tcp_listen(struct aether_tcp_stream *s, uint32_t isn) {
    if (s) reset(s, isn, AETHER_TCP_LISTEN);
}
static void time_wait(struct aether_tcp_stream *s, uint64_t now) {
    s->state = AETHER_TCP_TIME_WAIT; s->time_wait_since = now;
}
static void update_rtt(struct aether_tcp_stream *s, uint64_t elapsed) {
    uint32_t sample = elapsed > MAX_RTO ? MAX_RTO : elapsed ? (uint32_t)elapsed : 1;
    if (!s->have_rtt) {
        s->srtt = sample; s->rttvar = (sample + 1) / 2; s->have_rtt = true;
    } else {
        uint32_t delta = s->srtt > sample ? s->srtt - sample : sample - s->srtt;
        s->rttvar = (3 * s->rttvar + delta + 3) / 4;
        s->srtt = (7 * s->srtt + sample + 7) / 8;
    }
    uint32_t rto = s->srtt + 4 * s->rttvar;
    s->rto = rto < INITIAL_RTO ? INITIAL_RTO : rto > MAX_RTO ? MAX_RTO : rto;
}
static void acknowledge(struct aether_tcp_stream *s, uint32_t ack, uint64_t now) {
    if (!s->flight || !s->sent || !after(ack, s->snd_una) || after(ack, s->snd_nxt)) return;
    uint32_t amount = ack - s->snd_una;
    if (s->flight_length) {
        if (amount > s->flight_length) return;
        s->tx_offset += (uint16_t)amount;
        s->flight_length -= (uint16_t)amount;
    } else if (amount != 1) return;
    s->snd_una = ack; s->flight_seq = ack;
    if (ack != s->snd_nxt) {
        /* A partial ACK restarts the retransmission timer. */
        s->sent_at = now; s->retries = 1;
        return;
    }
    if (!s->retries) update_rtt(s, now - s->sent_at);
    uint8_t flags = s->flight_flags;
    s->flight = s->sent = false;
    if (s->tx_offset == s->tx_length) s->tx_offset = s->tx_length = 0;
    if (flags & AETHER_TCP_FIN) {
        if (s->state == AETHER_TCP_FIN_WAIT_1) {
            s->state = AETHER_TCP_FIN_WAIT_2; s->state_since = now;
        }
        else if (s->state == AETHER_TCP_CLOSING) time_wait(s, now);
        else if (s->state == AETHER_TCP_LAST_ACK) s->state = AETHER_TCP_CLOSED;
    }
}
static void peer_options(struct aether_tcp_stream *s, const struct aether_tcp_segment *p) {
    s->peer_window = p->window;
    s->peer_mss = p->mss ? p->mss : AETHER_TCP_IPV6_MSS;
}
static bool present(const struct aether_tcp_stream *s, unsigned index) {
    return (s->present[index / 8] & (1u << (index % 8))) != 0;
}
static void set_present(struct aether_tcp_stream *s, unsigned index, bool value) {
    uint8_t mask = (uint8_t)(1u << (index % 8));
    if (value) s->present[index / 8] |= mask;
    else s->present[index / 8] &= (uint8_t)~mask;
}
static void receive_fin(struct aether_tcp_stream *s, uint64_t now) {
    if (s->state == AETHER_TCP_ESTABLISHED) s->state = AETHER_TCP_CLOSE_WAIT;
    else if (s->state == AETHER_TCP_FIN_WAIT_1) s->state = AETHER_TCP_CLOSING;
    else if (s->state == AETHER_TCP_FIN_WAIT_2) time_wait(s, now);
    else return;
    ++s->rcv_nxt; s->fin_pending = false;
    for (size_t i = 0; i < sizeof(s->present); ++i) s->present[i] = 0;
}
/* Store only bytes inside the advertised receive window. The bitmap maps
   sequence offsets from rcv_nxt onto a ring, so overlapping retransmissions
   cannot overwrite bytes already accepted. */
static void receive_data(struct aether_tcp_stream *s, const struct aether_tcp_segment *p,
                         int32_t offset, uint64_t now) {
    unsigned window = AETHER_TCP_RX_CAPACITY - s->rx_length;
    int64_t fin_offset = (int64_t)offset + (int64_t)p->length;
    if ((p->flags & AETHER_TCP_FIN) && !s->fin_pending && fin_offset >= 0 &&
        (uint64_t)fin_offset < window) {
        s->fin_pending = true; s->fin_sequence = s->rcv_nxt + (uint32_t)fin_offset;
    }
    for (size_t i = 0; i < p->length; ++i) {
        int64_t at = (int64_t)offset + (int64_t)i;
        if (at < 0) continue;
        if ((uint64_t)at >= window || (s->fin_pending &&
            (uint32_t)at >= s->fin_sequence - s->rcv_nxt)) break;
        unsigned index = (s->reorder_head + (unsigned)at) % AETHER_TCP_RX_CAPACITY;
        if (!present(s, index)) { s->reorder[index] = p->payload[i]; set_present(s, index, true); }
    }
    while (s->rx_length < AETHER_TCP_RX_CAPACITY) {
        if (s->fin_pending && s->fin_sequence == s->rcv_nxt) {
            receive_fin(s, now); break;
        }
        unsigned index = s->reorder_head;
        if (!present(s, index)) break;
        if ((unsigned)s->rx_start + s->rx_length == AETHER_TCP_RX_CAPACITY) {
            copy(s->rx, s->rx + s->rx_start, s->rx_length); s->rx_start = 0;
        }
        s->rx[s->rx_start + s->rx_length++] = s->reorder[index];
        set_present(s, index, false);
        s->reorder_head = (uint16_t)((index + 1) % AETHER_TCP_RX_CAPACITY);
        ++s->rcv_nxt;
    }
    s->ack_pending = true;
}
void aether_tcp_input(struct aether_tcp_stream *s, const struct aether_tcp_segment *p, uint64_t now) {
    if (!s || !p || s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED ||
        (p->flags & AETHER_TCP_URG)) return;
    if (s->state == AETHER_TCP_LISTEN) {
        if ((p->flags & (AETHER_TCP_SYN | AETHER_TCP_ACK | AETHER_TCP_RST | AETHER_TCP_FIN)) != AETHER_TCP_SYN ||
            p->length) return;
        s->rcv_nxt = p->sequence + 1;
        peer_options(s, p);
        s->state = AETHER_TCP_SYN_RECEIVED;
        flight(s, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
        return;
    }
    if (s->state == AETHER_TCP_SYN_SENT) {
        bool valid_ack = (p->flags & AETHER_TCP_ACK) && s->sent && p->acknowledgement == s->snd_nxt;
        if (p->flags & AETHER_TCP_RST) {
            if (valid_ack) s->state = AETHER_TCP_FAILED;
            return;
        }
        if (!valid_ack || !(p->flags & AETHER_TCP_SYN) || (p->flags & AETHER_TCP_FIN) || p->length) return;
        acknowledge(s, p->acknowledgement, now);
        s->rcv_nxt = p->sequence + 1;
        peer_options(s, p);
        s->state = AETHER_TCP_ESTABLISHED; s->ack_pending = true;
        return;
    }
    if (s->state == AETHER_TCP_SYN_RECEIVED) {
        if ((p->flags & AETHER_TCP_SYN) && !(p->flags & AETHER_TCP_ACK) && p->sequence + 1 == s->rcv_nxt) {
            s->sent = false;
            return;
        }
        if (p->sequence != s->rcv_nxt || !(p->flags & AETHER_TCP_ACK) ||
            !s->sent || p->acknowledgement != s->snd_nxt) return;
        if (p->flags & AETHER_TCP_RST) { s->state = AETHER_TCP_FAILED; return; }
        acknowledge(s, p->acknowledgement, now);
        s->state = AETHER_TCP_ESTABLISHED;
    }
    if (s->state == AETHER_TCP_TIME_WAIT) {
        if ((p->flags & AETHER_TCP_FIN) && !(p->flags & (AETHER_TCP_SYN | AETHER_TCP_RST)) &&
            p->sequence + (uint32_t)p->length + 1 == s->rcv_nxt) {
            s->ack_pending = true; s->time_wait_since = now;
        }
        return;
    }
    if (p->length > AETHER_TCP_MAX_PAYLOAD || (p->length && !p->payload)) return;
    int32_t offset = (int32_t)(p->sequence - s->rcv_nxt);
    unsigned window = AETHER_TCP_RX_CAPACITY - s->rx_length;
    size_t span = p->length + ((p->flags & AETHER_TCP_FIN) != 0);
    bool acceptable = span ? window && (int64_t)offset < window && (int64_t)offset + (int64_t)span > 0 :
                             offset == 0 || (offset > 0 && (uint32_t)offset < window);
    if (!acceptable) {
        if (!(p->flags & AETHER_TCP_RST)) s->ack_pending = true;
        return;
    }
    if (p->flags & AETHER_TCP_RST) {
        if (!offset) s->state = AETHER_TCP_FAILED;
        else s->ack_pending = true;
        return;
    }
    if (p->flags & AETHER_TCP_SYN) { s->ack_pending = true; return; }
    if (!(p->flags & AETHER_TCP_ACK) || after(p->acknowledgement, s->snd_nxt)) {
        s->ack_pending = true; return;
    }
    s->peer_window = p->window;
    acknowledge(s, p->acknowledgement, now);
    if (s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_TIME_WAIT) return;
    if (span && (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_FIN_WAIT_1 ||
                 s->state == AETHER_TCP_FIN_WAIT_2)) receive_data(s, p, offset, now);
    else if (span) s->ack_pending = true;
}
size_t aether_tcp_write(struct aether_tcp_stream *s, const uint8_t *data, size_t length) {
    if (!s || !data || !length || s->close_requested || s->tx_length ||
        (s->state != AETHER_TCP_ESTABLISHED && s->state != AETHER_TCP_CLOSE_WAIT)) return 0;
    if (length > AETHER_TCP_TX_CAPACITY) length = AETHER_TCP_TX_CAPACITY;
    copy(s->tx, data, length);
    s->tx_length = (uint16_t)length; s->tx_offset = 0;
    return length;
}
size_t aether_tcp_read(struct aether_tcp_stream *s, uint8_t *data, size_t capacity) {
    if (!s || !data || !capacity) return 0;
    size_t count = s->rx_length < capacity ? s->rx_length : capacity;
    copy(data, s->rx + s->rx_start, count);
    s->rx_start += (uint16_t)count; s->rx_length -= (uint16_t)count;
    if (!s->rx_length) s->rx_start = 0;
    if (count) s->ack_pending = true;
    return count;
}
void aether_tcp_close(struct aether_tcp_stream *s) {
    if (!s) return;
    if (s->state == AETHER_TCP_LISTEN || s->state == AETHER_TCP_SYN_SENT ||
        s->state == AETHER_TCP_SYN_RECEIVED) {
        s->state = AETHER_TCP_CLOSED; s->flight = false;
    } else s->close_requested = true;
}
void aether_tcp_expire(struct aether_tcp_stream *s, uint64_t now) {
    if (!s) return;
    if (s->state == AETHER_TCP_TIME_WAIT && now - s->time_wait_since >= AETHER_TCP_TIME_WAIT_TICKS)
        s->state = AETHER_TCP_CLOSED;
    else if (s->state == AETHER_TCP_FIN_WAIT_2 && now - s->state_since >= AETHER_TCP_FIN_WAIT_2_TICKS)
        s->state = AETHER_TCP_FAILED;
}
bool aether_tcp_ready(const struct aether_tcp_stream *s, uint64_t now) {
    if (!s || s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED || s->state == AETHER_TCP_LISTEN)
        return false;
    if (s->state == AETHER_TCP_TIME_WAIT) return s->ack_pending;
    if (s->flight && (!s->sent || now - s->sent_at >= s->rto)) return true;
    if (s->ack_pending) return true;
    if (s->flight || (s->state != AETHER_TCP_ESTABLISHED && s->state != AETHER_TCP_CLOSE_WAIT)) return false;
    if (s->tx_offset < s->tx_length && s->peer_window) return true;
    if (s->close_requested && !s->tx_length) return true;
    return !s->peer_window && s->tx_length && now - s->last_probe >= INITIAL_RTO;
}
bool aether_tcp_poll(struct aether_tcp_stream *s, uint64_t now, struct aether_tcp_segment *out) {
    if (!s || !out) return false;
    aether_tcp_expire(s, now);
    if (s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED || s->state == AETHER_TCP_LISTEN)
        return false;
    if (!s->flight && (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_CLOSE_WAIT)) {
        if (s->tx_offset < s->tx_length && s->peer_window) {
            uint16_t count = s->tx_length - s->tx_offset;
            if (count > s->peer_mss) count = s->peer_mss;
            if (count > s->peer_window) count = s->peer_window;
            flight(s, AETHER_TCP_ACK | AETHER_TCP_PSH, count);
        } else if (s->close_requested && !s->tx_length) {
            s->state = s->state == AETHER_TCP_ESTABLISHED ? AETHER_TCP_FIN_WAIT_1 : AETHER_TCP_LAST_ACK;
            flight(s, AETHER_TCP_FIN | AETHER_TCP_ACK, 0);
        }
    }
    bool transmit = s->flight && (!s->sent || now - s->sent_at >= s->rto);
    if (transmit) {
        if (s->sent) {
            if (s->retries >= MAX_RETRIES) { s->state = AETHER_TCP_FAILED; s->flight = false; return false; }
            ++s->retries;
            s->rto = s->rto > MAX_RTO / 2 ? MAX_RTO : s->rto * 2;
        }
        s->sent = true; s->sent_at = now;
        out->sequence = s->flight_seq; out->flags = s->flight_flags;
        out->payload = s->flight_length ? s->tx + s->tx_offset : 0;
        out->length = s->flight_length;
        if (out->flags & AETHER_TCP_SYN) out->mss = AETHER_TCP_IPV6_MSS;
        else out->mss = 0;
    } else {
        bool probe = !s->peer_window && s->tx_length && now - s->last_probe >= INITIAL_RTO;
        if (!s->ack_pending && !probe) return false;
        out->sequence = probe ? s->snd_nxt - 1 : s->snd_nxt;
        out->flags = AETHER_TCP_ACK; out->payload = 0; out->length = 0; out->mss = 0;
        if (probe) s->last_probe = now;
    }
    out->acknowledgement = s->rcv_nxt;
    out->window = (uint16_t)(AETHER_TCP_RX_CAPACITY - s->rx_length);
    s->ack_pending = false;
    return true;
}
