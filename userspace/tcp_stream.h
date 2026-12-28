#ifndef AETHER_TCP_STREAM_H
#define AETHER_TCP_STREAM_H
#include "ipv6_tcp.h"

#define AETHER_TCP_TX_CAPACITY 8192u
#define AETHER_TCP_RX_CAPACITY 2048u
#define AETHER_TCP_MAX_FLIGHT 8u
#define AETHER_TCP_TICKS_PER_SECOND 100u
#define AETHER_TCP_PAWS_IDLE_TICKS (24ull * 24ull * 60ull * 60ull * AETHER_TCP_TICKS_PER_SECOND)
#define AETHER_TCP_TIME_WAIT_TICKS 12000u
#define AETHER_TCP_FIN_WAIT_2_TICKS 6000u

enum aether_tcp_state {
    AETHER_TCP_CLOSED, AETHER_TCP_LISTEN, AETHER_TCP_SYN_SENT, AETHER_TCP_SYN_RECEIVED,
    AETHER_TCP_ESTABLISHED, AETHER_TCP_FIN_WAIT_1, AETHER_TCP_FIN_WAIT_2,
    AETHER_TCP_CLOSE_WAIT, AETHER_TCP_CLOSING, AETHER_TCP_LAST_ACK,
    AETHER_TCP_TIME_WAIT, AETHER_TCP_FAILED
};
struct aether_tcp_sent {
    uint32_t sequence;
    uint16_t length;
    uint64_t sent_at;
    bool retransmitted, limited_transmit;
};
/* Bounded send queue, retransmission records, and receive reassembly. */
struct aether_tcp_stream {
    enum aether_tcp_state state;
    uint32_t snd_una, snd_nxt, rcv_nxt, flight_seq, snd_wl1, snd_wl2, urgent_mark, urgent_send_mark;
    uint32_t high_rxt, rescue_rxt, pipe, rto_recover;
    uint32_t rto, srtt, rttvar;
    uint64_t sent_at, time_wait_since, state_since, last_probe;
    uint64_t data_timer, last_data_sent;
    uint32_t cwnd, ssthresh, recover, avoidance_credit, probe_interval;
    uint32_t limited_transmit_bytes;
    uint32_t recent_received, peer_window, dsack_left, dsack_right;
    uint32_t ts_offset, ts_recent, last_ts_sent, last_ack_sent;
    uint64_t ts_recent_at;
    uint16_t local_mss, peer_mss, tx_length, tx_offset, rx_start, rx_length;
    uint16_t reorder_head, reorder_count;
    uint32_t fin_sequence;
    uint8_t flight_flags, retries, sent_count, duplicate_acks, data_retries, peer_window_scale;
    uint8_t limited_transmit_pending;
    bool flight, sent, ack_pending, close_requested, have_rtt, fin_pending;
    bool fast_recovery, retransmit, have_sent_data, peer_sack, have_recent, window_scaling;
    bool rto_recovery_pending;
    bool timestamps, have_ts_sent, dsack_pending;
    bool ecn, ecn_echo, ecn_reduced, cwr_pending, urgent_valid, urgent_send_valid;
    struct aether_tcp_sent segments[AETHER_TCP_MAX_FLIGHT];
    /* Indexed by absolute sequence number modulo the send-buffer capacity. */
    uint8_t sacked[(AETHER_TCP_TX_CAPACITY + 7u) / 8u];
    uint8_t tx[AETHER_TCP_TX_CAPACITY], rx[AETHER_TCP_RX_CAPACITY];
    uint8_t reorder[AETHER_TCP_RX_CAPACITY], present[(AETHER_TCP_RX_CAPACITY + 7u) / 8u];
};
/* The caller supplies the initial sequence number. */
void aether_tcp_open(struct aether_tcp_stream *stream, uint32_t initial_sequence);
void aether_tcp_listen(struct aether_tcp_stream *stream, uint32_t initial_sequence);
/* Select an interface MTU from a validated Router Advertisement. */
bool aether_tcp_set_local_mtu(struct aether_tcp_stream *stream, uint32_t mtu);
void aether_tcp_input(struct aether_tcp_stream *stream, const struct aether_tcp_segment *segment, uint64_t now);
size_t aether_tcp_write(struct aether_tcp_stream *stream, const uint8_t *data, size_t length);
size_t aether_tcp_write_urgent(struct aether_tcp_stream *stream, const uint8_t *data, size_t length);
size_t aether_tcp_read(struct aether_tcp_stream *stream, uint8_t *data, size_t capacity);
/* Returns the receive urgent boundary as bytes from the first unread stream
   byte. The distance may exceed buffered data while the marker is in flight. */
bool aether_tcp_urgent_offset(const struct aether_tcp_stream *stream, uint16_t *offset);
void aether_tcp_close(struct aether_tcp_stream *stream);
/* Produces one segment. Call only when the network can transmit immediately.
   Addresses and ports are supplied by the caller after this function returns. */
void aether_tcp_expire(struct aether_tcp_stream *stream, uint64_t now);
bool aether_tcp_ready(const struct aether_tcp_stream *stream, uint64_t now);
bool aether_tcp_poll(struct aether_tcp_stream *stream, uint64_t now, struct aether_tcp_segment *segment);
#endif
