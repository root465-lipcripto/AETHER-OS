#include "tcp_stream.h"

#define INITIAL_RTO 100u
#define MAX_RTO 6000u
#define MAX_RETRIES 6u
#define TCP_DUP_THRESH 3u
static uint32_t minimum(uint32_t a, uint32_t b) { return a < b ? a : b; }
static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
/* TCP sequence comparisons are valid for distances smaller than 2^31. */
static bool after(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
static void reset(struct aether_tcp_stream *s, uint32_t isn, enum aether_tcp_state state) {
    s->state = state;
    s->snd_una = s->snd_nxt = s->flight_seq = isn; s->rcv_nxt = 0;
    s->snd_wl1 = s->snd_wl2 = 0;
    s->rto = INITIAL_RTO; s->srtt = s->rttvar = 0;
    s->sent_at = s->time_wait_since = s->state_since = s->last_probe = 0;
    s->peer_window = 65535; s->local_mss = AETHER_TCP_IPV6_MSS;
    s->peer_mss = AETHER_TCP_IPV6_MSS;
    s->tx_length = s->tx_offset = s->rx_start = s->rx_length = 0;
    s->reorder_head = s->reorder_count = 0; s->fin_sequence = 0; s->fin_pending = false;
    s->data_timer = s->last_data_sent = 0;
    s->probe_interval = INITIAL_RTO;
    s->cwnd = 2u * AETHER_TCP_IPV6_MSS; s->ssthresh = AETHER_TCP_TX_CAPACITY;
    s->recover = s->avoidance_credit = 0; s->sent_count = s->duplicate_acks = s->data_retries = 0;
    s->high_rxt = s->rescue_rxt = s->snd_una - 1; s->pipe = 0;
    s->rto_recover = 0; s->rto_recovery_pending = false;
    s->limited_transmit_bytes = 0; s->limited_transmit_pending = false;
    s->fast_recovery = s->retransmit = s->have_sent_data = false;
    s->peer_sack = s->have_recent = s->dsack_pending = false; s->recent_received = 0;
    s->dsack_left = s->dsack_right = 0;
    s->window_scaling = false; s->peer_window_scale = 0;
    s->timestamps = s->have_ts_sent = false;
    s->ecn = s->ecn_echo = s->ecn_reduced = s->cwr_pending = false;
    s->ts_offset = isn; s->ts_recent = s->last_ts_sent = s->last_ack_sent = 0;
    s->ts_recent_at = 0;
    for (size_t i = 0; i < sizeof(s->present); ++i) s->present[i] = 0;
    for (size_t i = 0; i < sizeof(s->sacked); ++i) s->sacked[i] = 0;
    s->flight_flags = s->retries = 0;
    s->flight = s->sent = s->ack_pending = s->close_requested = s->have_rtt = false;
}
static void flight(struct aether_tcp_stream *s, uint8_t flags) {
    s->flight = true; s->sent = false; s->retries = 0;
    s->flight_seq = s->snd_nxt; s->flight_flags = flags;
    s->snd_nxt += ((flags & AETHER_TCP_SYN) != 0) + ((flags & AETHER_TCP_FIN) != 0);
}
void aether_tcp_open(struct aether_tcp_stream *s, uint32_t isn) {
    if (!s) return;
    reset(s, isn, AETHER_TCP_SYN_SENT);
    flight(s, AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR);
}
void aether_tcp_listen(struct aether_tcp_stream *s, uint32_t isn) {
    if (s) reset(s, isn, AETHER_TCP_LISTEN);
}
bool aether_tcp_set_local_mtu(struct aether_tcp_stream *s, uint32_t mtu) {
    if (!s || mtu < 1280u || mtu > 1500u) return false;
    uint32_t mss = mtu - 60u;
    if (mss > AETHER_TCP_IPV6_MAX_MSS) mss = AETHER_TCP_IPV6_MAX_MSS;
    if (s->local_mss == mss) return true;
    bool reduced = mss < s->local_mss;
    s->local_mss = (uint16_t)mss;
    uint32_t initial_window = 2u * minimum(s->local_mss, s->peer_mss);
    if (s->cwnd > initial_window) s->cwnd = initial_window;
    if (reduced && s->sent_count) s->retransmit = true;
    return true;
}
static uint16_t data_mss(const struct aether_tcp_stream *s) {
    uint32_t option_reserve = s->peer_sack ? 36u : (s->timestamps ? 12u : 0u);
    uint32_t local = s->local_mss > option_reserve ? s->local_mss - option_reserve : 1u;
    return (uint16_t)minimum(local, s->peer_mss);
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
static uint32_t maximum(uint32_t a, uint32_t b) { return a > b ? a : b; }
_Static_assert((AETHER_TCP_TX_CAPACITY & (AETHER_TCP_TX_CAPACITY - 1u)) == 0, "power of two send buffer");
static bool is_sacked(const struct aether_tcp_stream *s, uint32_t sequence) {
    unsigned index = sequence & (AETHER_TCP_TX_CAPACITY - 1u);
    return (s->sacked[index / 8] & (1u << (index % 8))) != 0;
}
static void mark_sacked(struct aether_tcp_stream *s, uint32_t sequence, bool value) {
    unsigned index = sequence & (AETHER_TCP_TX_CAPACITY - 1u);
    uint8_t mask = (uint8_t)(1u << (index % 8));
    if (value) s->sacked[index / 8] |= mask;
    else s->sacked[index / 8] &= (uint8_t)~mask;
}
static void clear_sacks(struct aether_tcp_stream *s) {
    for (size_t i = 0; i < sizeof(s->sacked); ++i) s->sacked[i] = 0;
}
static bool receive_sacks(struct aether_tcp_stream *s, const struct aether_tcp_segment *p) {
    if (!s->peer_sack || !(p->flags & AETHER_TCP_ACK) || p->sack_count > AETHER_TCP_MAX_SACK ||
        after(s->snd_una, p->acknowledgement) || after(p->acknowledgement, s->snd_nxt)) return false;
    uint32_t ack_offset = p->acknowledgement - s->snd_una;
    bool new_sack = false;
    for (unsigned i = 0; i < p->sack_count; ++i) {
        uint32_t left = p->sacks[i].left - s->snd_una, right = p->sacks[i].right - s->snd_una;
        if (left < ack_offset || right <= left || right > s->tx_offset) continue;
        for (uint32_t j = left; j < right; ++j) {
            uint32_t sequence = s->snd_una + j;
            if (!is_sacked(s, sequence)) new_sack = true;
            mark_sacked(s, sequence, true);
        }
    }
    return new_sack;
}
/* RFC 6675 IsLost: enough SACKed bytes or DupThresh discontiguous SACK runs
   above the first missing sequence. */
static bool segment_sack_lost(const struct aether_tcp_stream *s,
                              const struct aether_tcp_sent *seg) {
    uint32_t start = seg->sequence - s->snd_una, end = start + seg->length;
    if (end > s->tx_offset) return false;
    bool hole = false, in_sack = false;
    unsigned above = 0, runs = 0;
    for (uint32_t j = start; j < end; ++j)
        if (!is_sacked(s, s->snd_una + j)) { hole = true; break; }
    if (!hole) return false;
    for (uint32_t j = end; j < s->tx_offset; ++j) {
        bool sacked = is_sacked(s, s->snd_una + j);
        if (sacked) {
            ++above;
            if (!in_sack) ++runs;
        }
        in_sack = sacked;
    }
    return above > (TCP_DUP_THRESH - 1u) * s->peer_mss || runs >= TCP_DUP_THRESH;
}
/* RFC 6675 SetPipe. The reverse walk keeps the count and run total for
   SACKed octets strictly above the current sequence number. */
static uint32_t sack_pipe(const struct aether_tcp_stream *s) {
    uint32_t pipe = 0, sacked_above = 0, sack_runs_above = 0;
    bool higher_is_sacked = false;
    for (uint32_t i = s->tx_offset; i-- > 0;) {
        bool lost = sacked_above > (TCP_DUP_THRESH - 1u) * s->peer_mss ||
                    sack_runs_above >= TCP_DUP_THRESH;
        bool sacked = is_sacked(s, s->snd_una + i);
        if (!sacked) {
            if (!lost) ++pipe;
            if (!after(s->snd_una + i, s->high_rxt)) ++pipe;
        } else {
            ++sacked_above;
            if (!higher_is_sacked) ++sack_runs_above;
        }
        higher_is_sacked = sacked;
    }
    return pipe;
}
static bool sack_lost(const struct aether_tcp_stream *s) {
    if (!s->peer_sack) return false;
    for (unsigned i = 0; i < s->sent_count; ++i)
        if (!s->segments[i].retransmitted && segment_sack_lost(s, &s->segments[i])) return true;
    return false;
}
/* Prefer an unsacked range in a record not yet retransmitted. If a partial
   ACK leaves only previously retransmitted data, retry the oldest hole. */
static struct aether_tcp_sent *retransmit_range(struct aether_tcp_stream *s,
                                               uint32_t *offset, uint16_t *length) {
    bool have_sacks = false;
    if (s->peer_sack) {
        for (uint32_t i = 0; i < s->tx_offset; ++i)
            if (is_sacked(s, s->snd_una + i)) { have_sacks = true; break; }
    }
    if (!have_sacks) {
        *offset = 0; *length = (uint16_t)minimum(s->segments[0].length, data_mss(s));
        return &s->segments[0];
    }
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (unsigned i = 0; i < s->sent_count; ++i) {
            struct aether_tcp_sent *seg = &s->segments[i];
            if (!pass && seg->retransmitted) continue;
            uint32_t start = seg->sequence - s->snd_una, end = start + seg->length;
            while (start < end && is_sacked(s, s->snd_una + start)) ++start;
            if (start == end) continue;
            uint32_t stop = start + 1;
            while (stop < end && !is_sacked(s, s->snd_una + stop)) ++stop;
            *offset = start; *length = (uint16_t)minimum(stop - start, data_mss(s));
            return seg;
        }
    }
    *offset = 0; *length = (uint16_t)minimum(s->segments[0].length, data_mss(s));
    return &s->segments[0];
}
static uint16_t sendable(const struct aether_tcp_stream *s);
static struct aether_tcp_sent *sent_record_at(struct aether_tcp_stream *s, uint32_t offset,
                                               uint32_t *end) {
    for (unsigned i = 0; i < s->sent_count; ++i) {
        uint32_t start = s->segments[i].sequence - s->snd_una;
        uint32_t stop = start + s->segments[i].length;
        if (offset >= start && offset < stop) {
            *end = stop;
            return &s->segments[i];
        }
    }
    return 0;
}
static bool sack_retransmit_range(struct aether_tcp_stream *s, uint32_t *offset,
                                  uint16_t *length, bool *rescue) {
    if (s->rescue_rxt == s->snd_una - 1) {
        uint32_t first = 0;
        while (first < s->tx_offset && is_sacked(s, s->snd_una + first)) ++first;
        if (first == s->tx_offset) return false;
        uint32_t end;
        struct aether_tcp_sent *seg = sent_record_at(s, first, &end);
        if (!seg) return false;
        uint32_t mss = data_mss(s);
        uint32_t limit = minimum(end, first + mss), stop = first;
        while (stop < limit && !is_sacked(s, s->snd_una + stop)) ++stop;
        if (first == stop) return false;
        *offset = first; *length = (uint16_t)(stop - first); *rescue = false;
        return true;
    }
    uint32_t high_sacked = 0, lost = UINT32_MAX, fallback = UINT32_MAX;
    uint32_t sacked_above = 0, runs_above = 0;
    bool higher_is_sacked = false, have_sack = false;
    for (uint32_t i = s->tx_offset; i-- > 0;) {
        bool sacked = is_sacked(s, s->snd_una + i);
        if (sacked && !have_sack) { high_sacked = i; have_sack = true; }
        if (!sacked && have_sack && i < high_sacked && after(s->snd_una + i, s->high_rxt)) {
            if (sacked_above > (TCP_DUP_THRESH - 1u) * s->peer_mss ||
                runs_above >= TCP_DUP_THRESH) lost = i;
            else fallback = i;
        }
        if (sacked) {
            ++sacked_above;
            if (!higher_is_sacked) ++runs_above;
        }
        higher_is_sacked = sacked;
    }
    uint32_t start = lost, rescue_end = 0;
    *rescue = false;
    if (start == UINT32_MAX) {
        /* NextSeg rule 2 (new data) takes priority over optimistic recovery. */
        if (sendable(s)) return false;
        start = fallback;
    }
    if (start == UINT32_MAX) {
        uint32_t high_ack = s->snd_una - 1;
        if (!after(high_ack, s->rescue_rxt)) return false;
        uint32_t highest = UINT32_MAX;
        for (uint32_t i = s->tx_offset; i-- > 0;)
            if (!is_sacked(s, s->snd_una + i)) { highest = i; break; }
        if (highest == UINT32_MAX) return false;
        start = highest;
        rescue_end = highest + 1;
        while (start && !is_sacked(s, s->snd_una + start - 1)) --start;
        uint32_t mss = s->peer_mss;
        mss = minimum(mss, data_mss(s));
        if (highest - start + 1 > mss) start = highest + 1 - mss;
        *rescue = true;
    }
    uint32_t end;
    struct aether_tcp_sent *seg = sent_record_at(s, start, &end);
    if (!seg) return false;
    uint32_t mss = s->peer_mss;
    mss = minimum(mss, data_mss(s));
    uint32_t stop = start;
    if (*rescue) stop = minimum(rescue_end, start + mss);
    else {
        uint32_t limit = minimum(end, start + mss);
        while (stop < limit && !is_sacked(s, s->snd_una + stop)) ++stop;
    }
    if (start >= stop) return false;
    *offset = start; *length = (uint16_t)(stop - start);
    return true;
}
static void congestion_loss(struct aether_tcp_stream *s, bool exclude_limited_transmit) {
    uint32_t flight = s->tx_offset;
    if (exclude_limited_transmit)
        flight = flight > s->limited_transmit_bytes ? flight - s->limited_transmit_bytes : 0;
    s->ssthresh = maximum(flight / 2u, 2u * s->peer_mss);
    if (s->ssthresh > AETHER_TCP_TX_CAPACITY) s->ssthresh = AETHER_TCP_TX_CAPACITY;
    s->avoidance_credit = 0;
}
static void acknowledge_data(struct aether_tcp_stream *s, uint32_t amount, uint64_t now) {
    if (!amount || amount > s->tx_offset) return;
    bool ambiguous = false, sampled = false;
    uint64_t sample = 0;
    uint32_t remaining = amount;
    while (remaining && s->sent_count) {
        struct aether_tcp_sent *seg = &s->segments[0];
        if (seg->retransmitted) ambiguous = true;
        uint32_t acknowledged_part = minimum(remaining, seg->length);
        if (seg->limited_transmit) {
            s->limited_transmit_bytes = s->limited_transmit_bytes > acknowledged_part ?
                s->limited_transmit_bytes - acknowledged_part : 0;
        }
        if (remaining < seg->length) {
            seg->sequence += remaining; seg->length -= (uint16_t)remaining;
            remaining = 0;
        } else {
            remaining -= seg->length;
            if (!sampled) { sample = now - seg->sent_at; sampled = true; }
            for (unsigned i = 1; i < s->sent_count; ++i) s->segments[i - 1] = s->segments[i];
            --s->sent_count;
        }
    }
    for (uint32_t i = 0; i < amount; ++i) mark_sacked(s, s->snd_una + i, false);
    for (unsigned i = amount; i < s->tx_length; ++i) s->tx[i - amount] = s->tx[i];
    s->tx_length -= (uint16_t)amount; s->tx_offset -= (uint16_t)amount;
    s->snd_una += amount; s->data_timer = now; s->data_retries = s->duplicate_acks = 0;
    s->limited_transmit_pending = false;
    if (s->rto_recovery_pending && !after(s->rto_recover, s->snd_una)) {
        s->rto_recovery_pending = false; s->rto_recover = 0;
    }
    if (s->urgent_send_valid && !after(s->urgent_send_mark, s->snd_una))
        s->urgent_send_valid = false;
    s->retransmit = false;
    if (sampled && !ambiguous && !s->timestamps) update_rtt(s, sample);
    if (s->fast_recovery) {
        if (!after(s->recover, s->snd_una)) {
            s->fast_recovery = false; s->cwnd = s->ssthresh;
            s->pipe = 0; s->limited_transmit_bytes = 0;
        } else if (s->peer_sack) {
            s->pipe = sack_pipe(s);
            s->retransmit = s->pipe < s->cwnd && sack_lost(s);
        } else {
            s->cwnd = minimum(AETHER_TCP_TX_CAPACITY,
                maximum(s->ssthresh, s->cwnd > amount ? s->cwnd - amount : 0) + s->peer_mss);
            s->retransmit = s->sent_count != 0;
        }
    } else if (s->cwnd < s->ssthresh) {
        s->cwnd = minimum(AETHER_TCP_TX_CAPACITY, s->cwnd + minimum(amount, s->peer_mss));
    } else {
        s->avoidance_credit += amount * s->peer_mss;
        uint32_t increase = s->avoidance_credit / s->cwnd;
        s->avoidance_credit %= s->cwnd;
        s->cwnd = minimum(AETHER_TCP_TX_CAPACITY, s->cwnd + increase);
    }
}
static void acknowledge(struct aether_tcp_stream *s, uint32_t ack, uint64_t now) {
    if (!after(ack, s->snd_una) || after(ack, s->snd_nxt)) return;
    if (!s->flight) {
        if (s->tx_offset) acknowledge_data(s, ack - s->snd_una, now);
        return;
    }
    if (!s->sent || ack != s->snd_nxt) return;
    s->snd_una = ack; s->flight_seq = ack;
    if (!s->retries) update_rtt(s, now - s->sent_at);
    uint8_t flags = s->flight_flags;
    s->flight = s->sent = false;
    if (flags & AETHER_TCP_FIN) {
        if (s->state == AETHER_TCP_FIN_WAIT_1) {
            s->state = AETHER_TCP_FIN_WAIT_2; s->state_since = now;
        }
        else if (s->state == AETHER_TCP_CLOSING) time_wait(s, now);
        else if (s->state == AETHER_TCP_LAST_ACK) s->state = AETHER_TCP_CLOSED;
    }
}
static void duplicate_ack(struct aether_tcp_stream *s, bool new_sack) {
    if (!s->tx_offset || !s->sent_count) return;
    if (s->duplicate_acks < 255) ++s->duplicate_acks;
    bool first_lost = s->peer_sack && segment_sack_lost(s, &s->segments[0]);
    if (!s->fast_recovery && !s->rto_recovery_pending && !first_lost &&
        s->duplicate_acks <= 2 && (!s->peer_sack || new_sack) &&
        s->limited_transmit_pending < 2) {
        uint32_t mss = s->peer_mss;
        mss = data_mss(s);
        uint32_t limit = s->cwnd + 2u * mss;
        uint32_t reserved = (uint32_t)s->limited_transmit_pending * mss;
        if (mss && (uint32_t)s->sent_count + s->limited_transmit_pending < AETHER_TCP_MAX_FLIGHT &&
            s->tx_offset + reserved < s->tx_length && s->tx_offset + reserved < s->peer_window &&
            s->tx_offset + reserved < limit)
            ++s->limited_transmit_pending;
    }
    if (!s->fast_recovery && !s->rto_recovery_pending &&
        (s->duplicate_acks >= TCP_DUP_THRESH || first_lost)) {
        s->limited_transmit_pending = 0;
        congestion_loss(s, true);
        s->cwnd = s->peer_sack ? s->ssthresh :
            minimum(AETHER_TCP_TX_CAPACITY, s->ssthresh + 3u * s->peer_mss);
        s->recover = s->snd_nxt; s->fast_recovery = true; s->retransmit = true;
        if (s->peer_sack) {
            s->high_rxt = s->snd_una - 1;
            s->rescue_rxt = s->high_rxt;
            s->pipe = sack_pipe(s);
        }
    } else if (s->fast_recovery) {
        if (s->peer_sack) {
            s->pipe = sack_pipe(s);
            s->retransmit = s->pipe < s->cwnd;
        } else if (s->duplicate_acks > 3) {
            s->cwnd = minimum(AETHER_TCP_TX_CAPACITY, s->cwnd + s->peer_mss);
            if (sack_lost(s)) s->retransmit = true;
        }
    }
}
static void peer_options(struct aether_tcp_stream *s, const struct aether_tcp_segment *p, uint64_t now) {
    s->peer_window = p->window;
    s->snd_wl1 = p->sequence; s->snd_wl2 = p->acknowledgement;
    if (!p->window) { s->last_probe = now; s->probe_interval = s->rto; }
    s->peer_mss = p->mss ? (uint16_t)minimum(p->mss, AETHER_TCP_IPV6_MAX_MSS) : AETHER_TCP_IPV6_MSS;
    s->cwnd = 2u * minimum(s->peer_mss, s->local_mss);
    s->peer_sack = p->sack_permitted;
    s->window_scaling = p->window_scale_present;
    s->peer_window_scale = p->window_scale > 14 ? 14 : p->window_scale;
    s->timestamps = p->timestamp_present;
    if (s->timestamps) { s->ts_recent = p->ts_value; s->ts_recent_at = now; }
}
static bool present(const struct aether_tcp_stream *s, unsigned index) {
    return (s->present[index / 8] & (1u << (index % 8))) != 0;
}
static void set_present(struct aether_tcp_stream *s, unsigned index, bool value) {
    uint8_t mask = (uint8_t)(1u << (index % 8));
    if (value) s->present[index / 8] |= mask;
    else s->present[index / 8] &= (uint8_t)~mask;
}
static bool received_at(const struct aether_tcp_stream *s, unsigned offset) {
    return present(s, (s->reorder_head + offset) % AETHER_TCP_RX_CAPACITY);
}
static void report_options(struct aether_tcp_stream *s, struct aether_tcp_segment *out, uint64_t now) {
    out->sack_count = 0; out->sack_permitted = (out->flags & AETHER_TCP_SYN) != 0;
    /* The receive buffer is 2048 bytes, so our advertised shift is zero.
       A SYN-ACK offers scaling only when the initial SYN offered it. */
    out->window_scale_present = (out->flags & AETHER_TCP_SYN) &&
        (s->state == AETHER_TCP_SYN_SENT || s->window_scaling);
    out->window_scale = 0;
    out->timestamp_present = !(out->flags & AETHER_TCP_RST) &&
        (s->timestamps || s->state == AETHER_TCP_SYN_SENT);
    out->ts_value = out->ts_echo = 0;
    if (out->timestamp_present) {
        out->ts_value = (uint32_t)now + s->ts_offset;
        out->ts_echo = s->timestamps ? s->ts_recent : 0;
        s->last_ts_sent = out->ts_value; s->have_ts_sent = true;
    }
    if (out->flags & AETHER_TCP_ACK) s->last_ack_sent = out->acknowledgement;
    if (s->ecn && s->ecn_echo && (out->flags & AETHER_TCP_ACK)) out->flags |= AETHER_TCP_ECE;
    if (!s->peer_sack || !(out->flags & AETHER_TCP_ACK) || (out->flags & AETHER_TCP_SYN)) return;
    unsigned window = AETHER_TCP_RX_CAPACITY - s->rx_length;
    unsigned first = window, end = window;
    uint32_t recent = s->recent_received - s->rcv_nxt;
    unsigned limit = s->timestamps ? 3u : AETHER_TCP_MAX_SACK;
    if (s->dsack_pending) {
        out->sacks[out->sack_count++] = (struct aether_tcp_sack){s->dsack_left, s->dsack_right};
        s->dsack_pending = false;
    }
    if (!s->reorder_count) return;
    if (s->have_recent && recent < window && received_at(s, recent)) {
        first = recent; end = recent + 1;
        while (first && received_at(s, first - 1)) --first;
        while (end < window && received_at(s, end)) ++end;
        out->sacks[out->sack_count++] = (struct aether_tcp_sack){s->rcv_nxt + first, s->rcv_nxt + end};
    }
    for (unsigned i = 0; i < window && out->sack_count < limit;) {
        if (i == first) { i = end; continue; }
        if (!received_at(s, i)) { ++i; continue; }
        unsigned left = i++;
        while (i < window && i != first && received_at(s, i)) ++i;
        out->sacks[out->sack_count++] = (struct aether_tcp_sack){s->rcv_nxt + left, s->rcv_nxt + i};
    }
}
static void receive_fin(struct aether_tcp_stream *s, uint64_t now) {
    if (s->state == AETHER_TCP_ESTABLISHED) s->state = AETHER_TCP_CLOSE_WAIT;
    else if (s->state == AETHER_TCP_FIN_WAIT_1) s->state = AETHER_TCP_CLOSING;
    else if (s->state == AETHER_TCP_FIN_WAIT_2) time_wait(s, now);
    else return;
    ++s->rcv_nxt; s->fin_pending = false;
    s->reorder_count = 0;
    for (size_t i = 0; i < sizeof(s->present); ++i) s->present[i] = 0;
}
/* Store only bytes inside the advertised receive window. The bitmap maps
   sequence offsets from rcv_nxt onto a ring, so overlapping retransmissions
   cannot overwrite bytes already accepted. */
static void receive_data(struct aether_tcp_stream *s, const struct aether_tcp_segment *p,
                         int32_t offset, uint64_t now) {
    unsigned window = AETHER_TCP_RX_CAPACITY - s->rx_length;
    bool duplicate = false;
    uint32_t duplicate_left = 0, duplicate_right = 0;
    /* Bytes below RCV.NXT are already cumulatively acknowledged. */
    if (offset < 0) {
        uint32_t count = (uint32_t)(-(int64_t)offset);
        if (count > p->length) count = (uint32_t)p->length;
        if (count) {
            duplicate = true; duplicate_left = p->sequence;
            duplicate_right = p->sequence + count;
        }
    }
    if ((p->flags & AETHER_TCP_URG) && p->urgent_pointer && p->length) {
        uint32_t mark = p->sequence + p->urgent_pointer;
        int32_t distance = (int32_t)(mark - (s->rcv_nxt - s->rx_length));
        if (distance >= 0 && (uint32_t)distance <= window &&
            (!s->urgent_valid || (int32_t)(mark - s->urgent_mark) > 0)) {
            s->urgent_mark = mark; s->urgent_valid = true;
        }
    }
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
        if (!present(s, index)) {
            s->reorder[index] = p->payload[i]; set_present(s, index, true); ++s->reorder_count;
        } else if (!duplicate) {
            /* Report the first contiguous overlap with queued out-of-order data. */
            size_t run = i;
            while (run < p->length) {
                int64_t pos = (int64_t)offset + (int64_t)run;
                if (pos < 0 || (uint64_t)pos >= window ||
                    !received_at(s, (unsigned)pos)) break;
                ++run;
            }
            duplicate = true; duplicate_left = p->sequence + (uint32_t)i;
            duplicate_right = p->sequence + (uint32_t)run;
        }
        s->recent_received = s->rcv_nxt + (uint32_t)at; s->have_recent = true;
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
        --s->reorder_count;
        s->reorder_head = (uint16_t)((index + 1) % AETHER_TCP_RX_CAPACITY);
        ++s->rcv_nxt;
    }
    if (duplicate && s->peer_sack) {
        s->dsack_left = duplicate_left; s->dsack_right = duplicate_right;
        s->dsack_pending = true;
    }
    s->ack_pending = true;
}
void aether_tcp_input(struct aether_tcp_stream *s, const struct aether_tcp_segment *p, uint64_t now) {
    if (!s || !p || s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED) return;
    if (s->state == AETHER_TCP_LISTEN) {
        if ((p->flags & (AETHER_TCP_SYN | AETHER_TCP_ACK | AETHER_TCP_RST | AETHER_TCP_FIN)) != AETHER_TCP_SYN ||
            p->length) return;
        s->rcv_nxt = p->sequence + 1;
        peer_options(s, p, now);
        s->ecn = (p->flags & (AETHER_TCP_ECE | AETHER_TCP_CWR)) ==
                 (AETHER_TCP_ECE | AETHER_TCP_CWR);
        s->state = AETHER_TCP_SYN_RECEIVED;
        flight(s, AETHER_TCP_SYN | AETHER_TCP_ACK | (s->ecn ? AETHER_TCP_ECE : 0));
        return;
    }
    if (s->state == AETHER_TCP_SYN_SENT) {
        bool valid_ack = (p->flags & AETHER_TCP_ACK) && s->sent && p->acknowledgement == s->snd_nxt;
        if (p->flags & AETHER_TCP_RST) {
            if (valid_ack) s->state = AETHER_TCP_FAILED;
            return;
        }
        if ((p->flags & AETHER_TCP_SYN) && !(p->flags & (AETHER_TCP_ACK | AETHER_TCP_FIN)) && !p->length) {
            s->rcv_nxt = p->sequence + 1;
            peer_options(s, p, now);
            s->ecn = (p->flags & (AETHER_TCP_ECE | AETHER_TCP_CWR)) ==
                     (AETHER_TCP_ECE | AETHER_TCP_CWR);
            s->state = AETHER_TCP_SYN_RECEIVED;
            /* RFC 9293 simultaneous open: answer with our original SYN
               sequence. The local SYN already advanced SND.NXT. */
            s->flight = true; s->sent = false; s->retries = 0;
            s->flight_seq = s->snd_una;
            s->flight_flags = AETHER_TCP_SYN | AETHER_TCP_ACK | (s->ecn ? AETHER_TCP_ECE : 0);
            return;
        }
        if (!valid_ack || !(p->flags & AETHER_TCP_SYN) || (p->flags & AETHER_TCP_FIN) || p->length) return;
        acknowledge(s, p->acknowledgement, now);
        s->rcv_nxt = p->sequence + 1;
        peer_options(s, p, now);
        s->ecn = (p->flags & (AETHER_TCP_ECE | AETHER_TCP_CWR)) == AETHER_TCP_ECE;
        s->state = AETHER_TCP_ESTABLISHED; s->ack_pending = true;
        return;
    }
    /* Check PAWS on arrival, before queuing any out-of-order data. RST
       processing is exempt. An idle connection may have crossed the
       timestamp clock's serial-number boundary. */
    bool ecn_signal = false;
    if (s->timestamps && !(p->flags & (AETHER_TCP_SYN | AETHER_TCP_RST))) {
        if (!p->timestamp_present) return;
        if ((int32_t)(p->ts_value - s->ts_recent) < 0 &&
            now - s->ts_recent_at < AETHER_TCP_PAWS_IDLE_TICKS) {
            s->ack_pending = true;
            return;
        }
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
        if (!(p->flags & AETHER_TCP_RST)) {
            /* An old data segment can be outside the receive window while
               still qualifying for a DSACK below the cumulative ACK. */
            if (s->peer_sack && (p->flags & AETHER_TCP_ACK) &&
                !(p->flags & AETHER_TCP_SYN) && p->length <= AETHER_TCP_MAX_PAYLOAD &&
                p->payload && offset < 0) {
                uint32_t count = (uint32_t)(-(int64_t)offset);
                if (count > p->length) count = (uint32_t)p->length;
                if (count) {
                    s->dsack_left = p->sequence; s->dsack_right = p->sequence + count;
                    s->dsack_pending = true;
                }
            }
            s->ack_pending = true;
        }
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
    if (s->ecn) {
        if (p->flags & AETHER_TCP_CWR) s->ecn_echo = false;
        if ((p->flags & AETHER_TCP_ECE) && !s->ecn_reduced) ecn_signal = true;
        if (p->length && (p->traffic_class & 3u) == 3u) s->ecn_echo = true;
    }
    if (s->timestamps && p->timestamp_present) {
        bool expired = now - s->ts_recent_at >= AETHER_TCP_PAWS_IDLE_TICKS;
        if ((expired || (int32_t)(p->ts_value - s->ts_recent) >= 0) &&
            !after(p->sequence, s->last_ack_sent)) {
            s->ts_recent = p->ts_value; s->ts_recent_at = now;
        }
    }
    bool new_sack = receive_sacks(s, p);
    bool counted_duplicate = false;
    bool window_update = !after(s->snd_una, p->acknowledgement) &&
        (after(p->sequence, s->snd_wl1) ||
         (p->sequence == s->snd_wl1 && !after(s->snd_wl2, p->acknowledgement)));
    if (window_update) {
        uint32_t window = (uint32_t)p->window << (s->window_scaling ? s->peer_window_scale : 0);
        if (p->window && p->acknowledgement == s->snd_una && !p->length && !(p->flags & AETHER_TCP_FIN) &&
            window == s->peer_window) {
            duplicate_ack(s, new_sack);
            counted_duplicate = true;
        }
        if (s->peer_window && !window) {
            s->last_probe = now; s->probe_interval = s->rto;
        } else if (!s->peer_window && window) {
            s->data_timer = now; s->data_retries = 0; s->probe_interval = INITIAL_RTO;
        }
        s->peer_window = window; s->snd_wl1 = p->sequence; s->snd_wl2 = p->acknowledgement;
    }
    bool advancing = after(p->acknowledgement, s->snd_una);
    acknowledge(s, p->acknowledgement, now);
    if (new_sack && !counted_duplicate) duplicate_ack(s, true);
    if (ecn_signal) {
        s->ssthresh = maximum(s->tx_offset / 2u, 2u * s->peer_mss);
        if (s->ssthresh > AETHER_TCP_TX_CAPACITY) s->ssthresh = AETHER_TCP_TX_CAPACITY;
        s->cwnd = s->ssthresh;
        s->avoidance_credit = 0;
        s->recover = s->snd_nxt;
        s->ecn_reduced = true;
        s->cwr_pending = true;
    }
    if (advancing && s->timestamps && p->timestamp_present && s->have_ts_sent) {
        uint32_t elapsed = ((uint32_t)now + s->ts_offset) - p->ts_echo;
        if (!after(p->ts_echo, s->last_ts_sent) && elapsed <= MAX_RTO)
            update_rtt(s, elapsed);
    }
    if (advancing && !ecn_signal && s->ecn_reduced && !after(s->recover, p->acknowledgement))
        s->ecn_reduced = false;
    if (s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_TIME_WAIT) return;
    if (span && (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_FIN_WAIT_1 ||
                 s->state == AETHER_TCP_FIN_WAIT_2)) receive_data(s, p, offset, now);
    else if (span) s->ack_pending = true;
}
size_t aether_tcp_write(struct aether_tcp_stream *s, const uint8_t *data, size_t length) {
    if (!s || !data || !length || s->close_requested || s->tx_length == AETHER_TCP_TX_CAPACITY ||
        (s->state != AETHER_TCP_ESTABLISHED && s->state != AETHER_TCP_CLOSE_WAIT)) return 0;
    if (length > AETHER_TCP_TX_CAPACITY - s->tx_length) length = AETHER_TCP_TX_CAPACITY - s->tx_length;
    copy(s->tx + s->tx_length, data, length);
    s->tx_length += (uint16_t)length;
    return length;
}
size_t aether_tcp_write_urgent(struct aether_tcp_stream *s, const uint8_t *data, size_t length) {
    size_t count = aether_tcp_write(s, data, length);
    if (count) {
        s->urgent_send_mark = s->snd_una + s->tx_length;
        s->urgent_send_valid = true;
    }
    return count;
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
bool aether_tcp_urgent_offset(const struct aether_tcp_stream *s, uint16_t *offset) {
    if (!s || !offset || !s->urgent_valid) return false;
    uint32_t first_unread = s->rcv_nxt - s->rx_length;
    int32_t distance = (int32_t)(s->urgent_mark - first_unread);
    if (distance < 0 || (uint32_t)distance > AETHER_TCP_RX_CAPACITY) return false;
    *offset = (uint16_t)distance;
    return true;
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
static uint16_t sendable(const struct aether_tcp_stream *s) {
    uint32_t in_flight = s->fast_recovery && s->peer_sack ? s->pipe : s->tx_offset;
    if (s->sent_count >= AETHER_TCP_MAX_FLIGHT || s->tx_offset >= s->tx_length ||
        in_flight >= s->cwnd || s->tx_offset >= s->peer_window) return 0;
    uint32_t count = minimum(s->tx_length - s->tx_offset, data_mss(s));
    count = minimum(count, s->cwnd - in_flight);
    return (uint16_t)minimum(count, s->peer_window - s->tx_offset);
}
static uint16_t limited_sendable(const struct aether_tcp_stream *s) {
    if (!s->limited_transmit_pending || s->sent_count >= AETHER_TCP_MAX_FLIGHT ||
        s->tx_offset >= s->tx_length || s->tx_offset >= s->peer_window) return 0;
    uint32_t mss = data_mss(s);
    uint32_t limit = s->cwnd + 2u * mss;
    if (!mss || s->tx_offset >= limit) return 0;
    uint32_t count = minimum(s->tx_length - s->tx_offset, mss);
    count = minimum(count, s->peer_window - s->tx_offset);
    count = minimum(count, limit - s->tx_offset);
    return (uint16_t)count;
}
bool aether_tcp_ready(const struct aether_tcp_stream *s, uint64_t now) {
    if (!s || s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED || s->state == AETHER_TCP_LISTEN)
        return false;
    if (s->state == AETHER_TCP_TIME_WAIT) return s->ack_pending;
    if (s->flight && (!s->sent || now - s->sent_at >= s->rto)) return true;
    if (s->ack_pending) return true;
    if (s->flight || (s->state != AETHER_TCP_ESTABLISHED && s->state != AETHER_TCP_CLOSE_WAIT)) return false;
    if (!s->peer_window && (s->tx_length || s->close_requested))
        return now - s->last_probe >= s->probe_interval;
    if (s->sent_count && (s->retransmit || now - s->data_timer >= s->rto)) return true;
    if (sendable(s) || limited_sendable(s) || (s->close_requested && !s->tx_length)) return true;
    return false;
}
bool aether_tcp_poll(struct aether_tcp_stream *s, uint64_t now, struct aether_tcp_segment *out) {
    if (!s || !out) return false;
    out->traffic_class = 0;
    aether_tcp_expire(s, now);
    if (s->state == AETHER_TCP_CLOSED || s->state == AETHER_TCP_FAILED || s->state == AETHER_TCP_LISTEN)
        return false;
    if (!s->flight && (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_CLOSE_WAIT) &&
        s->close_requested && !s->tx_length && s->peer_window) {
        s->state = s->state == AETHER_TCP_ESTABLISHED ? AETHER_TCP_FIN_WAIT_1 : AETHER_TCP_LAST_ACK;
        flight(s, AETHER_TCP_FIN | AETHER_TCP_ACK);
    }
    bool control = s->flight && (!s->sent || now - s->sent_at >= s->rto);
    bool data = false, probe = false;
    if (control) {
        if (s->sent) {
            if (s->retries >= MAX_RETRIES) { s->state = AETHER_TCP_FAILED; s->flight = false; return false; }
            ++s->retries;
            s->rto = s->rto > MAX_RTO / 2 ? MAX_RTO : s->rto * 2;
        }
        s->sent = true; s->sent_at = now;
        out->sequence = s->flight_seq; out->flags = s->flight_flags;
        out->payload = 0; out->length = 0;
        out->mss = (out->flags & AETHER_TCP_SYN) ? s->local_mss : 0;
    } else if (!s->flight && (s->state == AETHER_TCP_ESTABLISHED || s->state == AETHER_TCP_CLOSE_WAIT)) {
        if (!s->tx_offset && s->have_sent_data && now - s->last_data_sent >= s->rto) {
            s->cwnd = minimum(s->cwnd, 2u * s->peer_mss);
            s->avoidance_credit = 0;
        }
        if (!s->peer_window && (s->tx_length || s->close_requested)) {
            if (now - s->last_probe >= s->probe_interval) {
                if (!s->tx_offset && s->tx_length) {
                    struct aether_tcp_sent *seg = &s->segments[0];
                    seg->sequence = s->snd_nxt; seg->length = 1; seg->sent_at = now;
                    seg->retransmitted = true; seg->limited_transmit = false;
                    s->sent_count = 1; s->tx_offset = 1; ++s->snd_nxt;
                    s->data_timer = now;
                }
                out->sequence = s->tx_offset ? s->snd_una : s->snd_nxt - 1;
                out->payload = s->tx_offset ? s->tx : 0; out->length = s->tx_offset ? 1 : 0;
                if (s->sent_count) s->segments[0].retransmitted = true;
                out->flags = AETHER_TCP_ACK; out->mss = 0; probe = true;
                s->last_probe = now;
                s->probe_interval = s->probe_interval > MAX_RTO / 2 ? MAX_RTO : s->probe_interval * 2;
            }
        } else if (s->sent_count && (s->retransmit || now - s->data_timer >= s->rto)) {
            bool timeout = now - s->data_timer >= s->rto;
            bool sack_recovery = s->peer_sack && s->fast_recovery && !timeout;
            bool rescue = false;
            uint32_t offset = 0;
            uint16_t length = s->segments[0].length;
            struct aether_tcp_sent *seg = &s->segments[0];
            bool selected = false;
            if (sack_recovery && s->retransmit &&
                (s->pipe < s->cwnd || s->rescue_rxt == s->snd_una - 1))
                selected = sack_retransmit_range(s, &offset, &length, &rescue);
            if (sack_recovery && !selected) s->retransmit = false;
            if (!timeout && sack_recovery && !selected) {
                uint16_t available = sendable(s);
                if (available) {
                    struct aether_tcp_sent *new_seg = &s->segments[s->sent_count++];
                    new_seg->sequence = s->snd_nxt; new_seg->length = available;
                    new_seg->sent_at = now; new_seg->retransmitted = false;
                    new_seg->limited_transmit = false;
                    out->sequence = s->snd_nxt; out->length = available;
                    out->payload = s->tx + s->tx_offset;
                    for (unsigned i = 0; i < available; ++i) mark_sacked(s, s->snd_nxt + i, false);
                    s->tx_offset += available; s->snd_nxt += available; s->pipe += available;
                    data = true;
                }
            }
            if (!data && !timeout && sack_recovery && !selected) {
                s->retransmit = false;
            } else if (!data) {
                if (timeout) {
                    if (s->data_retries >= MAX_RETRIES) { s->state = AETHER_TCP_FAILED; return false; }
                    ++s->data_retries;
                    if (s->fast_recovery && !s->rto_recovery_pending) {
                        s->rto_recovery_pending = true; s->rto_recover = s->snd_nxt;
                    }
                    congestion_loss(s, false); s->cwnd = s->peer_mss;
                    s->fast_recovery = false; s->duplicate_acks = 0;
                    s->limited_transmit_bytes = 0; s->limited_transmit_pending = false;
                    s->high_rxt = s->rescue_rxt = s->snd_una - 1; s->pipe = 0;
                    clear_sacks(s);
                    s->rto = s->rto > MAX_RTO / 2 ? MAX_RTO : s->rto * 2;
                    length = (uint16_t)minimum(length, data_mss(s));
                    s->cwnd = minimum(s->cwnd, minimum(s->peer_mss, s->local_mss));
                }
                if (!timeout && sack_recovery) {
                    uint32_t record_end;
                    seg = sent_record_at(s, offset, &record_end);
                } else if (!timeout) seg = retransmit_range(s, &offset, &length);
                if (!seg) return false;
                out->sequence = s->snd_una + offset; out->length = length; out->payload = s->tx + offset;
                bool first_recovery_retransmit = sack_recovery && s->rescue_rxt == s->snd_una - 1;
                if (sack_recovery) {
                    uint32_t range_end = offset + length;
                    for (unsigned i = 0; i < s->sent_count; ++i) {
                        uint32_t start = s->segments[i].sequence - s->snd_una;
                        uint32_t end = start + s->segments[i].length;
                        if (start < range_end && end > offset) s->segments[i].retransmitted = true;
                    }
                } else seg->retransmitted = true;
                s->retransmit = false;
                if (sack_recovery) {
                    uint32_t last = out->sequence + length - 1u;
                    if (!rescue && after(last, s->high_rxt)) s->high_rxt = last;
                    if (rescue) s->rescue_rxt = s->recover - 1;
                    else if (first_recovery_retransmit) s->rescue_rxt = last;
                    s->pipe = sack_pipe(s);
                }
                if (!offset) s->data_timer = now;
                data = true;
            }
        } else {
            bool limited = limited_sendable(s) != 0;
            uint16_t count = limited ? limited_sendable(s) : sendable(s);
            if (count) {
                struct aether_tcp_sent *seg = &s->segments[s->sent_count++];
                seg->sequence = s->snd_nxt; seg->length = count; seg->sent_at = now; seg->retransmitted = false;
                seg->limited_transmit = limited;
                out->sequence = s->snd_nxt; out->length = count; out->payload = s->tx + s->tx_offset;
                if (!s->tx_offset) s->data_timer = now;
                for (unsigned i = 0; i < count; ++i) mark_sacked(s, s->snd_nxt + i, false);
                s->tx_offset += count; s->snd_nxt += count; data = true;
                if (s->fast_recovery && s->peer_sack) s->pipe += count;
                if (limited) {
                    s->limited_transmit_bytes += count;
                    --s->limited_transmit_pending;
                }
            }
        }
        if (data) {
            out->flags = AETHER_TCP_ACK | AETHER_TCP_PSH;
            if (s->cwr_pending) { out->flags |= AETHER_TCP_CWR; s->cwr_pending = false; }
            out->traffic_class = s->ecn ? 2u : 0u;
            out->mss = 0;
            s->last_data_sent = now; s->have_sent_data = true;
        }
    }
    if (!control && !data && !probe) {
        if (!s->ack_pending) return false;
        out->sequence = s->snd_nxt;
        out->flags = AETHER_TCP_ACK; out->payload = 0; out->length = 0; out->mss = 0;
    }
    out->urgent_pointer = 0;
    if (out->length && s->urgent_send_valid) {
        int32_t distance = (int32_t)(s->urgent_send_mark - out->sequence);
        if (distance > 0 && distance <= UINT16_MAX) {
            out->flags |= AETHER_TCP_URG;
            out->urgent_pointer = (uint16_t)distance;
        }
    }
    out->acknowledgement = s->rcv_nxt;
    out->window = (uint16_t)(AETHER_TCP_RX_CAPACITY - s->rx_length);
    report_options(s, out, now);
    s->ack_pending = false;
    return true;
}
