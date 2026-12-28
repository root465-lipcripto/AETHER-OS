#include "tcp_stream.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct aether_tcp_segment input(uint32_t seq, uint32_t ack, uint8_t flags, const char *data) {
    struct aether_tcp_segment p = {.sequence = seq, .acknowledgement = ack, .flags = flags,
                                    .window = 2048, .mss = 4};
    p.payload = (const uint8_t *)data;
    p.length = data ? strlen(data) : 0;
    return p;
}
static void mark_scoreboard(struct aether_tcp_stream *s, uint32_t sequence) {
    unsigned index = sequence & (AETHER_TCP_TX_CAPACITY - 1u);
    s->sacked[index / 8] |= (uint8_t)(1u << (index % 8));
}
static void established(struct aether_tcp_stream *s, uint32_t remote) {
    struct aether_tcp_segment out, p = input(remote - 1, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    aether_tcp_open(s, 100);
    assert(aether_tcp_poll(s, 0, &out));
    aether_tcp_input(s, &p, 1);
    assert(s->state == AETHER_TCP_ESTABLISHED && !s->ecn && aether_tcp_poll(s, 1, &out));
}
static void test_reorder(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    uint8_t data[AETHER_TCP_RX_CAPACITY], payload[AETHER_TCP_RX_CAPACITY];
    uint32_t base = UINT32_MAX - 3;
    established(&s, base);
    p = input(base + 4, 101, AETHER_TCP_ACK, "efgh"); aether_tcp_input(&s, &p, 2);
    assert(!s.rx_length && aether_tcp_poll(&s, 2, &out) && out.acknowledgement == base);
    p = input(base + 6, 101, AETHER_TCP_ACK, "GHij"); aether_tcp_input(&s, &p, 3);
    p = input(base + 10, 101, AETHER_TCP_ACK | AETHER_TCP_FIN, 0); aether_tcp_input(&s, &p, 4);
    assert(s.fin_pending && s.state == AETHER_TCP_ESTABLISHED);
    p = input(base + 2, 101, AETHER_TCP_ACK, "cdef"); aether_tcp_input(&s, &p, 5);
    p = input(base, 101, AETHER_TCP_ACK, "ab"); aether_tcp_input(&s, &p, 6);
    assert(s.state == AETHER_TCP_CLOSE_WAIT && s.rcv_nxt == base + 11 && !s.fin_pending);
    assert(aether_tcp_read(&s, data, sizeof(data)) == 10 && !memcmp(data, "abcdefghij", 10));

    established(&s, 1000);
    for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)(i % 251);
    p = input(2000, 101, AETHER_TCP_ACK, 0); p.payload = payload + 1000; p.length = 1048;
    aether_tcp_input(&s, &p, 2);
    p = input(1000, 101, AETHER_TCP_ACK, 0); p.payload = payload; p.length = 1000;
    aether_tcp_input(&s, &p, 3);
    assert(s.rx_length == sizeof(data) && s.rcv_nxt == 3048);
    assert(aether_tcp_poll(&s, 3, &out) && out.window == 0);
    p = input(3048, 101, AETHER_TCP_ACK, "x"); aether_tcp_input(&s, &p, 4);
    assert(s.rcv_nxt == 3048);
    assert(aether_tcp_read(&s, data, 1000) == 1000 && !memcmp(data, payload, 1000));
    p = input(3048, 101, AETHER_TCP_ACK, 0); p.payload = payload; p.length = 1000;
    aether_tcp_input(&s, &p, 5);
    assert(aether_tcp_read(&s, data, sizeof(data)) == sizeof(data));
    assert(!memcmp(data, payload + 1000, 1048) && !memcmp(data + 1048, payload, 1000));
    p = input(s.rcv_nxt - 2, 101, AETHER_TCP_ACK, "xxok"); aether_tcp_input(&s, &p, 6);
    assert(aether_tcp_read(&s, data, sizeof(data)) == 2 && !memcmp(data, "ok", 2));
}
static void test_urgent_pointer(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p = input(1002, 101, AETHER_TCP_ACK | AETHER_TCP_URG, "cd");
    uint8_t data[8]; uint16_t offset = 0;
    established(&s, 1000);
    p.urgent_pointer = 2;
    aether_tcp_input(&s, &p, 2);
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 4);
    p = input(1000, 101, AETHER_TCP_ACK, "ab");
    aether_tcp_input(&s, &p, 3);
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 4);
    assert(aether_tcp_read(&s, data, 2) == 2 && !memcmp(data, "ab", 2));
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 2);
    assert(aether_tcp_read(&s, data, 2) == 2 && !memcmp(data, "cd", 2));
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 0);
    p = input(1004, 101, AETHER_TCP_ACK, "ef");
    aether_tcp_input(&s, &p, 4);
    assert(aether_tcp_read(&s, data, 1) == 1 && data[0] == 'e');
    assert(!aether_tcp_urgent_offset(&s, &offset));
    p = input(1006, 101, AETHER_TCP_ACK | AETHER_TCP_URG, "gh");
    p.urgent_pointer = 2;
    aether_tcp_input(&s, &p, 5);
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 3);
    assert(aether_tcp_read(&s, data, sizeof(data)) == 3 && !memcmp(data, "fgh", 3));
    assert(aether_tcp_urgent_offset(&s, &offset) && offset == 0);
    p = input(1008, 101, AETHER_TCP_ACK, "i");
    aether_tcp_input(&s, &p, 6);
    assert(aether_tcp_read(&s, data, 1) == 1 && data[0] == 'i');
    assert(!aether_tcp_urgent_offset(&s, &offset));
}
static void test_urgent_send(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    established(&s, 1000);
    assert(aether_tcp_write(&s, (const uint8_t *)"ab", 2) == 2);
    assert(aether_tcp_write_urgent(&s, (const uint8_t *)"cde", 3) == 3);
    assert(aether_tcp_poll(&s, 2, &out) && out.sequence == 101 && out.length == 4 &&
           (out.flags & AETHER_TCP_URG) && out.urgent_pointer == 5);
    assert(aether_tcp_poll(&s, 3, &out) && out.sequence == 105 && out.length == 1 &&
           (out.flags & AETHER_TCP_URG) && out.urgent_pointer == 1);
    p = input(1000, 101, AETHER_TCP_ACK, 0);
    for (unsigned i = 0; i < 3; ++i) aether_tcp_input(&s, &p, 4 + i);
    assert(s.retransmit && aether_tcp_poll(&s, 7, &out) && out.sequence == 101 && out.length == 4 &&
           (out.flags & AETHER_TCP_URG) && out.urgent_pointer == 5);
    p = input(1000, 106, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 8);
    assert(!s.urgent_send_valid);
    assert(aether_tcp_write(&s, (const uint8_t *)"f", 1) == 1);
    assert(aether_tcp_poll(&s, 9, &out) && out.length == 1 && !(out.flags & AETHER_TCP_URG) &&
           out.urgent_pointer == 0);
}
static void test_congestion(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    const uint8_t data[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    established(&s, 1000);
    assert(s.cwnd == 8 && s.peer_mss == 4);
    assert(aether_tcp_write(&s, data, 30) == 30);
    assert(aether_tcp_write(&s, data + 30, sizeof(data) - 1 - 30) == sizeof(data) - 1 - 30);
    assert(aether_tcp_poll(&s, 2, &out) && out.sequence == 101 && out.length == 4);
    assert(aether_tcp_poll(&s, 3, &out) && out.sequence == 105 && out.length == 4);
    assert(!aether_tcp_poll(&s, 3, &out));
    p = input(1000, 105, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 4);
    assert(s.cwnd == 12 && s.tx_offset == 4);
    assert(aether_tcp_poll(&s, 5, &out) && out.sequence == 109);
    assert(aether_tcp_poll(&s, 6, &out) && out.sequence == 113);
    assert(!aether_tcp_poll(&s, 6, &out));
    for (unsigned i = 0; i < 3; ++i) aether_tcp_input(&s, &p, 7 + i);
    assert(s.fast_recovery && s.retransmit && s.ssthresh == 8 && s.recover == 117);
    assert(aether_tcp_poll(&s, 9, &out) && out.sequence == 105 && out.length == 4 &&
           !memcmp(out.payload, data + 4, 4));
    p.acknowledgement = 109; aether_tcp_input(&s, &p, 10);
    assert(s.fast_recovery && s.retransmit);
    assert(aether_tcp_poll(&s, 10, &out) && out.sequence == 109 && !memcmp(out.payload, data + 8, 4));
    p.acknowledgement = 117; aether_tcp_input(&s, &p, 11);
    assert(!s.fast_recovery && s.cwnd == 8 && !s.tx_offset);
    assert(aether_tcp_poll(&s, 12, &out) && out.sequence == 117);
    assert(aether_tcp_poll(&s, 13, &out) && out.sequence == 121);
    p.acknowledgement = 121; aether_tcp_input(&s, &p, 14);
    assert(s.cwnd > 8 && s.cwnd <= 12);
    uint32_t old_rto = s.rto;
    assert(aether_tcp_poll(&s, 14 + old_rto, &out) && out.sequence == 121 && out.length == 4);
    assert(s.cwnd == 4 && s.ssthresh == 8 && s.rto == 2 * old_rto && !s.fast_recovery);
    p.acknowledgement = 125; aether_tcp_input(&s, &p, 15 + old_rto);
    assert(!s.tx_offset);
    s.cwnd = 32;
    assert(aether_tcp_poll(&s, 15 + old_rto + s.rto, &out));
    assert(s.cwnd == 8);
    p = input(1001, s.snd_una, AETHER_TCP_ACK, 0); p.window = 10;
    aether_tcp_input(&s, &p, 1000);
    p.sequence = 1000; p.window = 2000; aether_tcp_input(&s, &p, 1001);
    assert(s.peer_window == 10);
}
static void test_persist(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    established(&s, 1000);
    assert(aether_tcp_write(&s, (const uint8_t *)"abcdefgh", 8) == 8);
    assert(aether_tcp_poll(&s, 2, &out) && out.length == 4);
    p = input(1000, 101, AETHER_TCP_ACK, 0); p.window = 0;
    aether_tcp_input(&s, &p, 3);
    uint64_t now = 3;
    for (unsigned i = 0; i < 10; ++i) {
        now += s.probe_interval;
        assert(aether_tcp_poll(&s, now, &out) && out.sequence == 101 && out.length == 1 &&
               out.payload[0] == 'a');
        aether_tcp_input(&s, &p, ++now);
        assert(s.state == AETHER_TCP_ESTABLISHED && !s.data_retries && !s.fast_recovery);
    }
    p.window = 2048; aether_tcp_input(&s, &p, now);
    assert(s.peer_window == 2048 && s.probe_interval == 100);
}
static void test_small_window_opens_after_queued_data(void) {
    static struct aether_tcp_stream s;
    static uint8_t data[1500];
    struct aether_tcp_segment out, p;
    aether_tcp_open(&s, 100);
    assert(aether_tcp_set_local_mtu(&s, 1500));
    assert(aether_tcp_poll(&s, 0, &out) && (out.flags & AETHER_TCP_SYN));
    p = input(999, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.window = 1; p.mss = 1440; p.timestamp_present = true; p.ts_value = 7000;
    aether_tcp_input(&s, &p, 1);
    assert(s.state == AETHER_TCP_ESTABLISHED && s.peer_window == 1);
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    assert(aether_tcp_poll(&s, 2, &out) && out.length == 1 && out.sequence == 101);
    p = input(1000, 102, AETHER_TCP_ACK, 0);
    p.window = 1400; p.timestamp_present = true; p.ts_value = 7001;
    aether_tcp_input(&s, &p, 3);
    assert(s.peer_window == 1400 && s.snd_una == 102 && s.tx_length == 1499 && !s.tx_offset);
    assert(aether_tcp_poll(&s, 4, &out) && out.sequence == 102 && out.length > 1280 - 60);
}
static void test_advertised_mtu(void) {
    static struct aether_tcp_stream s;
    static uint8_t data[4096];
    struct aether_tcp_segment out, p;

    aether_tcp_open(&s, 100);
    assert(aether_tcp_set_local_mtu(&s, 1500));
    assert(!aether_tcp_set_local_mtu(&s, 1279) && !aether_tcp_set_local_mtu(&s, 1501));
    assert(aether_tcp_poll(&s, 0, &out) && out.mss == 1440);
    p = input(999, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.mss = 1440; p.sack_permitted = true; p.timestamp_present = true;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out));
    s.cwnd = 4000;
    assert(aether_tcp_set_local_mtu(&s, 1500) && s.cwnd == 4000);
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    assert(aether_tcp_poll(&s, 2, &out) && out.length == 1404);
    assert(aether_tcp_set_local_mtu(&s, 1280));
    assert(aether_tcp_poll(&s, 3, &out) && out.length == 1184);

    aether_tcp_listen(&s, 0);
    assert(aether_tcp_set_local_mtu(&s, 1280));
    p = input(500, 0, AETHER_TCP_SYN, 0); p.mss = 1440;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out) && out.mss == 1220);
}
static void test_sack(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    uint32_t base = UINT32_MAX - 5;
    aether_tcp_open(&s, 100);
    assert(aether_tcp_poll(&s, 0, &out) && out.sack_permitted);
    p = input(base - 1, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.sack_permitted = true;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out) && !out.sack_count && s.peer_sack);
    p = input(base + 4, 101, AETHER_TCP_ACK, "efgh"); aether_tcp_input(&s, &p, 2);
    assert(aether_tcp_poll(&s, 2, &out) && out.sack_count == 1 &&
           out.sacks[0].left == base + 4 && out.sacks[0].right == base + 8);
    p = input(base + 10, 101, AETHER_TCP_ACK, "kl"); aether_tcp_input(&s, &p, 3);
    p = input(base + 8, 101, AETHER_TCP_ACK, "ij"); aether_tcp_input(&s, &p, 4);
    assert(aether_tcp_poll(&s, 4, &out) && out.sack_count == 1 &&
           out.sacks[0].left == base + 4 && out.sacks[0].right == base + 12);
    p = input(base + 16, 101, AETHER_TCP_ACK, "qrst"); aether_tcp_input(&s, &p, 5);
    assert(aether_tcp_poll(&s, 5, &out) && out.sack_count == 2 &&
           out.sacks[0].left == base + 16 && out.sacks[1].left == base + 4);
    p = input(base, 101, AETHER_TCP_ACK, "abcd"); aether_tcp_input(&s, &p, 6);
    assert(aether_tcp_poll(&s, 6, &out) && out.acknowledgement == base + 12 &&
           out.sack_count == 1 && out.sacks[0].left == base + 16);
    p = input(base + 2, 101, AETHER_TCP_ACK, "cd"); aether_tcp_input(&s, &p, 7);
    assert(aether_tcp_poll(&s, 7, &out) && out.sack_count == 2 &&
           out.sacks[0].left == base + 2 && out.sacks[0].right == base + 4 &&
           out.sacks[1].left == base + 16 && out.sacks[1].right == base + 20);
    p = input(base + 17, 101, AETHER_TCP_ACK, "rs"); aether_tcp_input(&s, &p, 8);
    assert(aether_tcp_poll(&s, 8, &out) && out.sack_count == 2 &&
           out.sacks[0].left == base + 17 && out.sacks[0].right == base + 19 &&
           out.sacks[1].left == base + 16 && out.sacks[1].right == base + 20);

    const uint8_t data[] = "abcdefghijklmnopqrstuvwxyz012345";
    s.cwnd = 32;
    assert(aether_tcp_write(&s, data, 32) == 32);
    for (unsigned i = 0; i < 8; ++i)
        assert(aether_tcp_poll(&s, 7 + i, &out) && out.sequence == 101 + 4 * i);
    p = input(base + 20, 101, AETHER_TCP_ACK, 0);
    p.sack_count = 3;
    p.sacks[0] = (struct aether_tcp_sack){105, 109};
    p.sacks[1] = (struct aether_tcp_sack){113, 133};
    p.sacks[2] = (struct aether_tcp_sack){133, 999};
    for (unsigned i = 0; i < 3; ++i) aether_tcp_input(&s, &p, 20 + i);
    assert(s.tx_offset == 32 && aether_tcp_poll(&s, 22, &out) &&
           out.sequence == 101 && out.length == 4 && !memcmp(out.payload, data, 4));
    aether_tcp_input(&s, &p, 23);
    assert(aether_tcp_poll(&s, 23, &out) && out.sequence == 109 && out.length == 4 &&
           !memcmp(out.payload, data + 8, 4));
    assert(!aether_tcp_poll(&s, 23, &out));
    assert(aether_tcp_poll(&s, s.data_timer + s.rto, &out) && out.sequence == 101 &&
           !s.fast_recovery);
    for (unsigned i = 0; i < sizeof(s.sacked); ++i) assert(!s.sacked[i]);
    aether_tcp_open(&s, 100);
    assert(aether_tcp_poll(&s, 0, &out));
    p = input(999, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.mss = AETHER_TCP_IPV6_MSS; p.sack_permitted = true;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out));
    static uint8_t large[AETHER_TCP_IPV6_MSS];
    assert(aether_tcp_write(&s, large, sizeof(large)) == sizeof(large));
    assert(aether_tcp_poll(&s, 2, &out) && out.length == AETHER_TCP_IPV6_MSS - 36);
}
static void test_sack_discontiguous_loss(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p = input(500, 100, AETHER_TCP_ACK, 0), out;
    aether_tcp_listen(&s, 0);
    s.state = AETHER_TCP_ESTABLISHED;
    s.snd_una = 100; s.snd_nxt = 120; s.rcv_nxt = 500;
    s.snd_wl1 = 500; s.snd_wl2 = 100;
    s.peer_window = 2048; s.peer_mss = 100; s.peer_sack = true;
    s.tx_length = s.tx_offset = 20; s.sent_count = 1;
    s.segments[0] = (struct aether_tcp_sent){.sequence = 100, .length = 4};
    p.sack_count = 2;
    p.sacks[0] = (struct aether_tcp_sack){105, 106};
    p.sacks[1] = (struct aether_tcp_sack){109, 110};
    aether_tcp_input(&s, &p, 1);
    assert(s.duplicate_acks == 1 && !s.fast_recovery && !s.retransmit);

    aether_tcp_listen(&s, 0);
    s.state = AETHER_TCP_ESTABLISHED;
    s.snd_una = 100; s.snd_nxt = 120; s.rcv_nxt = 500;
    s.snd_wl1 = 500; s.snd_wl2 = 100;
    s.peer_window = 2048; s.peer_mss = 100; s.peer_sack = true;
    s.tx_length = s.tx_offset = 20; s.sent_count = 1;
    s.segments[0] = (struct aether_tcp_sent){.sequence = 100, .length = 4};
    p.sack_count = 3;
    p.sacks[2] = (struct aether_tcp_sack){113, 114};
    p.window = 1024;
    aether_tcp_input(&s, &p, 1);
    assert(s.duplicate_acks == 1 && s.fast_recovery && s.retransmit && s.pipe == 12 && s.cwnd == 200 &&
           s.high_rxt == 99 && s.recover == 120);
    assert(aether_tcp_poll(&s, 2, &out) && out.sequence == 100 && out.length == 4 &&
           s.high_rxt == 103 && s.pipe == 16);
}
static void test_sack_nextseg_fallback_and_rescue(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment out;
    aether_tcp_listen(&s, 0);
    s.state = AETHER_TCP_ESTABLISHED;
    s.snd_una = 100; s.snd_nxt = 120; s.rcv_nxt = 500;
    s.tx_length = s.tx_offset = 20; s.peer_mss = 6; s.peer_window = 2048;
    s.cwnd = 200; s.peer_sack = s.fast_recovery = true;
    s.recover = 120; s.high_rxt = s.rescue_rxt = 103; s.pipe = 0;
    s.data_timer = 1; s.retransmit = true; s.sent_count = 5;
    for (unsigned i = 0; i < s.sent_count; ++i)
        s.segments[i] = (struct aether_tcp_sent){.sequence = 100 + i * 4, .length = 4};
    for (uint32_t seq = 112; seq < 116; ++seq) mark_scoreboard(&s, seq);
    assert(aether_tcp_poll(&s, 2, &out) && out.sequence == 104 && out.length == 4 &&
           s.high_rxt == 107);

    aether_tcp_listen(&s, 0);
    s.state = AETHER_TCP_ESTABLISHED;
    s.snd_una = 105; s.snd_nxt = 125; s.rcv_nxt = 500;
    s.tx_length = s.tx_offset = 20; s.peer_mss = 6; s.peer_window = 2048;
    s.cwnd = 200; s.peer_sack = s.fast_recovery = true;
    s.recover = 125; s.high_rxt = 114; s.rescue_rxt = 103; s.pipe = 0;
    s.data_timer = 1; s.retransmit = true; s.sent_count = 5;
    for (unsigned i = 0; i < s.sent_count; ++i)
        s.segments[i] = (struct aether_tcp_sent){.sequence = 105 + i * 4, .length = 4};
    for (uint32_t seq = 105; seq < 120; ++seq) mark_scoreboard(&s, seq);
    assert(aether_tcp_poll(&s, 2, &out) && out.sequence == 120 && out.length == 5 &&
           s.high_rxt == 114 && s.rescue_rxt == 124 && s.segments[3].retransmitted &&
           s.segments[4].retransmitted);
}
static void test_sack_rto_recovery_barrier(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    const uint8_t data[] = "abcdefghijkl";
    established(&s, 1000);
    s.cwnd = 12; s.peer_sack = true;
    assert(aether_tcp_write(&s, data, sizeof(data) - 1) == sizeof(data) - 1);
    for (unsigned i = 0; i < 3; ++i)
        assert(aether_tcp_poll(&s, 2 + i, &out) && out.sequence == 101 + i * 4);
    p = input(1001, 101, AETHER_TCP_ACK, 0); p.sack_count = 3;
    p.sacks[0] = (struct aether_tcp_sack){105, 106};
    p.sacks[1] = (struct aether_tcp_sack){108, 109};
    p.sacks[2] = (struct aether_tcp_sack){111, 112};
    aether_tcp_input(&s, &p, 5);
    assert(s.fast_recovery && s.retransmit);
    uint64_t timeout = s.data_timer + s.rto;
    assert(aether_tcp_poll(&s, timeout, &out) && out.sequence == 101 && out.length == 4 &&
           !s.fast_recovery && s.rto_recovery_pending && s.rto_recover == 113);
    aether_tcp_input(&s, &p, timeout + 1);
    assert(s.rto_recovery_pending && !s.fast_recovery && !s.retransmit);
    p.sack_count = 0; p.acknowledgement = 113;
    aether_tcp_input(&s, &p, timeout + 2);
    assert(!s.rto_recovery_pending && !s.fast_recovery && s.snd_una == 113);
}
static void test_limited_transmit(void) {
    static struct aether_tcp_stream s;
    static const uint8_t data[40] = {0};
    struct aether_tcp_segment p, out;
    established(&s, 1000);
    s.cwnd = 16; s.peer_sack = true;
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    for (unsigned i = 0; i < 4; ++i)
        assert(aether_tcp_poll(&s, 2 + i, &out) && out.sequence == 101 + i * 4 && out.length == 4);
    assert(s.tx_offset == 16 && s.cwnd == 16);

    p = input(1000, 101, AETHER_TCP_ACK, 0); p.sack_count = 1;
    p.sacks[0] = (struct aether_tcp_sack){105, 106};
    aether_tcp_input(&s, &p, 6);
    assert(s.duplicate_acks == 1 && s.limited_transmit_pending && !s.fast_recovery);
    assert(aether_tcp_ready(&s, 6) && aether_tcp_poll(&s, 6, &out) &&
           out.sequence == 117 && out.length == 4 && s.tx_offset == 20 &&
           s.cwnd == 16 && s.limited_transmit_bytes == 4);

    p.sacks[0] = (struct aether_tcp_sack){109, 110};
    aether_tcp_input(&s, &p, 7);
    assert(s.duplicate_acks == 2 && s.limited_transmit_pending && !s.fast_recovery);
    assert(aether_tcp_poll(&s, 7, &out) && out.sequence == 121 && out.length == 4 &&
           s.tx_offset == 24 && s.cwnd == 16 && s.limited_transmit_bytes == 8);

    p.sacks[0] = (struct aether_tcp_sack){113, 114};
    aether_tcp_input(&s, &p, 8);
    assert(s.duplicate_acks == 3 && s.fast_recovery && !s.limited_transmit_pending &&
           s.ssthresh == 8 && s.cwnd == 8 && s.limited_transmit_bytes == 8);

    established(&s, 1000);
    s.cwnd = 16; s.peer_sack = true;
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    for (unsigned i = 0; i < 4; ++i) assert(aether_tcp_poll(&s, 2 + i, &out));
    p = input(1000, 101, AETHER_TCP_ACK, 0); p.sack_count = 1;
    p.sacks[0] = (struct aether_tcp_sack){105, 106};
    aether_tcp_input(&s, &p, 6);
    p.sacks[0] = (struct aether_tcp_sack){109, 110};
    aether_tcp_input(&s, &p, 7);
    assert(s.duplicate_acks == 2 && s.limited_transmit_pending == 2 && !s.fast_recovery);
    assert(aether_tcp_poll(&s, 7, &out) && out.sequence == 117 && out.length == 4 &&
           s.limited_transmit_pending == 1);
    assert(aether_tcp_poll(&s, 7, &out) && out.sequence == 121 && out.length == 4 &&
           !s.limited_transmit_pending && s.tx_offset == 24 && s.cwnd == 16);

    established(&s, 1000);
    s.cwnd = 16;
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    for (unsigned i = 0; i < 4; ++i) assert(aether_tcp_poll(&s, 2 + i, &out));
    p = input(1000, 101, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 6); aether_tcp_input(&s, &p, 7);
    assert(!s.peer_sack && s.duplicate_acks == 2 && s.limited_transmit_pending == 2);
    assert(aether_tcp_poll(&s, 7, &out) && out.length == 4 && s.limited_transmit_pending == 1);
    assert(aether_tcp_poll(&s, 7, &out) && out.length == 4 && !s.limited_transmit_pending && s.cwnd == 16);

    established(&s, 1000);
    s.cwnd = 16; s.peer_sack = true;
    assert(aether_tcp_write(&s, data, sizeof(data)) == sizeof(data));
    for (unsigned i = 0; i < 4; ++i) assert(aether_tcp_poll(&s, 2 + i, &out));
    p = input(1000, 101, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 6);
    assert(s.duplicate_acks == 1 && !s.limited_transmit_pending);
    p.sack_count = 1; p.sacks[0] = (struct aether_tcp_sack){105, 106}; p.window = 18;
    aether_tcp_input(&s, &p, 7);
    assert(s.duplicate_acks == 2 && s.limited_transmit_pending && s.peer_window == 18);
    assert(aether_tcp_poll(&s, 7, &out) && out.length == 2 && s.tx_offset == 18 && s.cwnd == 16);
    p.acknowledgement = 105; p.sack_count = 0;
    aether_tcp_input(&s, &p, 8);
    assert(s.snd_una == 105 && s.tx_offset == 14 && s.limited_transmit_bytes == 2);
}
static void test_window_scaling(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    aether_tcp_open(&s, 100);
    assert(aether_tcp_poll(&s, 0, &out) && out.window_scale_present && !out.window_scale);
    p = input(999, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.window = 3; p.window_scale_present = true; p.window_scale = 4;
    aether_tcp_input(&s, &p, 1);
    assert(s.window_scaling && s.peer_window == 3);
    assert(aether_tcp_poll(&s, 1, &out) && !out.window_scale_present);
    p = input(1000, 101, AETHER_TCP_ACK, 0); p.window = 3;
    aether_tcp_input(&s, &p, 2);
    assert(s.peer_window == 48);
    assert(aether_tcp_write(&s, (const uint8_t *)"abcdefgh", 8) == 8);
    assert(aether_tcp_poll(&s, 3, &out) && out.length == 4);
    p.window = 0; aether_tcp_input(&s, &p, 4);
    assert(!s.peer_window);
    p.window = 65535; aether_tcp_input(&s, &p, 5);
    assert(s.peer_window == 65535u * 16u && s.probe_interval == 100);
    aether_tcp_listen(&s, 500);
    p = input(700, 0, AETHER_TCP_SYN, 0);
    aether_tcp_input(&s, &p, 0);
    assert(aether_tcp_poll(&s, 0, &out) && !out.window_scale_present);
    aether_tcp_listen(&s, 500);
    p.window_scale_present = true; p.window_scale = 20;
    aether_tcp_input(&s, &p, 0);
    assert(aether_tcp_poll(&s, 0, &out) && out.window_scale_present && !out.window_scale);
    p = input(701, 501, AETHER_TCP_ACK, 0); p.window = 65535;
    aether_tcp_input(&s, &p, 1);
    assert(s.state == AETHER_TCP_ESTABLISHED && s.peer_window == (65535u << 14));
    established(&s, 1000);
    p = input(1000, 101, AETHER_TCP_ACK, 0); p.window = 3;
    p.window_scale_present = true; p.window_scale = 10;
    aether_tcp_input(&s, &p, 2);
    assert(!s.window_scaling && s.peer_window == 3);
}
static void test_ecn(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    aether_tcp_listen(&s, 500);
    p = input(700, 0, AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR, 0);
    aether_tcp_input(&s, &p, 0);
    assert(s.ecn && aether_tcp_poll(&s, 0, &out) &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ACK | AETHER_TCP_ECE));
    p = input(701, 501, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 1);
    assert(s.state == AETHER_TCP_ESTABLISHED);
    p = input(701, 501, AETHER_TCP_ACK, "ce"); p.traffic_class = 3;
    aether_tcp_input(&s, &p, 2);
    assert(aether_tcp_poll(&s, 2, &out) && (out.flags & AETHER_TCP_ECE) &&
           out.traffic_class == 0);
    assert(aether_tcp_write(&s, (const uint8_t *)"abcd", 4) == 4);
    assert(aether_tcp_poll(&s, 3, &out) && out.length == 4 && out.traffic_class == 2);
    s.cwnd = 64;
    p = input(703, 505, AETHER_TCP_ACK | AETHER_TCP_ECE, 0);
    aether_tcp_input(&s, &p, 4);
    assert(s.cwnd == 8 && s.cwr_pending && s.ecn_reduced);
    aether_tcp_input(&s, &p, 5);
    assert(s.cwnd == 8 && s.cwr_pending && s.ecn_reduced);
    assert(aether_tcp_write(&s, (const uint8_t *)"xy", 2) == 2);
    assert(aether_tcp_poll(&s, 6, &out) && out.length == 2 &&
           (out.flags & AETHER_TCP_CWR) && out.traffic_class == 2 && !s.cwr_pending);
    p = input(703, 507, AETHER_TCP_ACK | AETHER_TCP_CWR, 0);
    aether_tcp_input(&s, &p, 7);
    assert(!s.ecn_echo);

    aether_tcp_listen(&s, 800);
    p = input(900, 0, AETHER_TCP_SYN, 0);
    aether_tcp_input(&s, &p, 0);
    assert(!s.ecn && aether_tcp_poll(&s, 0, &out) &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ACK));
}
static void test_simultaneous_open(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    aether_tcp_open(&s, 500);
    assert(aether_tcp_poll(&s, 0, &out) && out.sequence == 500 &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR));
    p = input(700, 0, AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR, 0);
    aether_tcp_input(&s, &p, 1);
    assert(s.state == AETHER_TCP_SYN_RECEIVED && s.ecn && s.snd_una == 500 && s.snd_nxt == 501);
    assert(aether_tcp_poll(&s, 1, &out) && out.sequence == 500 && out.acknowledgement == 701 &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ACK | AETHER_TCP_ECE));
    p = input(701, 501, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 2);
    assert(s.state == AETHER_TCP_ESTABLISHED && s.snd_una == 501 && s.snd_nxt == 501 && !s.flight);
}
static void test_timestamps(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment p, out;
    aether_tcp_open(&s, 100);
    assert(aether_tcp_poll(&s, 0, &out) && out.timestamp_present && out.ts_value == 100 && !out.ts_echo);
    p = input(999, 101, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.timestamp_present = true; p.ts_value = 5000; p.ts_echo = 100; p.sack_permitted = true;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out) && out.timestamp_present && out.ts_echo == 5000);
    p = input(1004, 101, AETHER_TCP_ACK, "efgh");
    p.timestamp_present = true; p.ts_value = 5005;
    aether_tcp_input(&s, &p, 2);
    assert(aether_tcp_poll(&s, 2, &out) && out.ts_echo == 5000 && out.sack_count == 1);
    p.sequence = 1000; p.payload = (const uint8_t *)"abcd"; p.ts_value = 5001;
    aether_tcp_input(&s, &p, 3);
    assert(s.rcv_nxt == 1008 && aether_tcp_poll(&s, 3, &out) && out.ts_echo == 5001);
    p.sequence = 1008; p.ts_value = 5000;
    aether_tcp_input(&s, &p, 4);
    assert(s.rcv_nxt == 1008 && aether_tcp_poll(&s, 4, &out) && out.ts_echo == 5001);
    p.timestamp_present = false; aether_tcp_input(&s, &p, 5);
    assert(s.rcv_nxt == 1008 && !aether_tcp_poll(&s, 5, &out));
    p.timestamp_present = true; p.ts_value = 5002;
    aether_tcp_input(&s, &p, 6);
    assert(aether_tcp_poll(&s, 6, &out) && out.ts_echo == 5002);
    assert(aether_tcp_write(&s, (const uint8_t *)"abcd", 4) == 4);
    assert(aether_tcp_poll(&s, 10, &out));
    uint32_t echo = out.ts_value;
    p = input(1012, 105, AETHER_TCP_ACK, 0);
    p.timestamp_present = true; p.ts_value = 5003; p.ts_echo = echo;
    aether_tcp_input(&s, &p, 20);
    assert(s.srtt > 1 && !s.tx_offset);
    s.ts_recent = UINT32_MAX - 2; s.ts_recent_at = 20;
    p.sequence = 1012; p.ts_value = 2; p.acknowledgement = 105;
    aether_tcp_input(&s, &p, 21);
    assert(s.ts_recent == 2);
    p.ts_value = UINT32_MAX - 10;
    aether_tcp_input(&s, &p, 21 + 24ull * 24 * 60 * 60 * AETHER_TCP_TICKS_PER_SECOND);
    assert(s.ts_recent == UINT32_MAX - 10);

    aether_tcp_listen(&s, 500);
    p = input(700, 0, AETHER_TCP_SYN, 0);
    aether_tcp_input(&s, &p, 0);
    assert(aether_tcp_poll(&s, 0, &out) && !out.timestamp_present);
    aether_tcp_listen(&s, 500);
    p.timestamp_present = true; p.ts_value = 77;
    aether_tcp_input(&s, &p, 0);
    assert(aether_tcp_poll(&s, 0, &out) && out.timestamp_present && out.ts_echo == 77);
    p = input(701, 501, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 1);
    assert(s.state == AETHER_TCP_SYN_RECEIVED);
    p.timestamp_present = true; p.ts_value = 78; aether_tcp_input(&s, &p, 2);
    assert(s.state == AETHER_TCP_ESTABLISHED);
}
int main(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment out, p;
    aether_tcp_open(&s, UINT32_MAX - 1);
    assert(aether_tcp_poll(&s, 0, &out) &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ECE | AETHER_TCP_CWR) && out.sequence == UINT32_MAX - 1);
    assert(!aether_tcp_poll(&s, 99, &out));
    assert(aether_tcp_poll(&s, 100, &out) && out.sequence == UINT32_MAX - 1 && s.rto == 200);
    p = input(100, 123, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 110); assert(s.state == AETHER_TCP_SYN_SENT);
    p.acknowledgement = UINT32_MAX;
    aether_tcp_input(&s, &p, 120); assert(s.state == AETHER_TCP_ESTABLISHED);
    assert(aether_tcp_poll(&s, 120, &out) && out.flags == AETHER_TCP_ACK && out.acknowledgement == 101);
    assert(aether_tcp_write(&s, (const uint8_t *)"abcdefgh", 8) == 8);
    assert(aether_tcp_poll(&s, 121, &out) && out.sequence == UINT32_MAX && out.length == 4 &&
           !memcmp(out.payload, "abcd", 4));
    p = input(101, 1, AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 122);
    assert(s.tx_offset == 2 && s.sent_count == 1 && s.segments[0].length == 2);
    assert(aether_tcp_poll(&s, 322, &out) && out.sequence == 1 && out.length == 2 &&
           !memcmp(out.payload, "cd", 2));
    p.acknowledgement = 3; aether_tcp_input(&s, &p, 323);
    assert(aether_tcp_poll(&s, 324, &out) && out.sequence == 3 && out.length == 4);
    p.acknowledgement = 7; aether_tcp_input(&s, &p, 325);
    assert(!s.tx_length);
    p = input(5000, 7, AETHER_TCP_ACK, "bad");
    aether_tcp_input(&s, &p, 326);
    assert(!s.rx_length && aether_tcp_poll(&s, 326, &out) && out.acknowledgement == 101);
    p = input(101, 7, AETHER_TCP_ACK | AETHER_TCP_PSH, "hello");
    aether_tcp_input(&s, &p, 327);
    uint8_t data[8];
    assert(aether_tcp_read(&s, data, 3) == 3 && !memcmp(data, "hel", 3));
    assert(aether_tcp_read(&s, data, sizeof(data)) == 2 && !memcmp(data, "lo", 2));
    assert(aether_tcp_poll(&s, 328, &out) && out.acknowledgement == 106);
    aether_tcp_close(&s);
    assert(aether_tcp_poll(&s, 329, &out) && out.flags == (AETHER_TCP_FIN | AETHER_TCP_ACK));
    p = input(106, 8, AETHER_TCP_FIN | AETHER_TCP_ACK, 0);
    aether_tcp_input(&s, &p, 330);
    assert(s.state == AETHER_TCP_TIME_WAIT && aether_tcp_poll(&s, 330, &out));
    p = input(103, 8, AETHER_TCP_FIN | AETHER_TCP_ACK, "llo");
    aether_tcp_input(&s, &p, 331);
    assert(aether_tcp_poll(&s, 331, &out) && out.acknowledgement == 107);
    assert(!aether_tcp_poll(&s, 331 + AETHER_TCP_TIME_WAIT_TICKS, &out) && s.state == AETHER_TCP_CLOSED);

    aether_tcp_listen(&s, 500);
    p = input(700, 0, AETHER_TCP_SYN, 0); aether_tcp_input(&s, &p, 0);
    assert(s.state == AETHER_TCP_SYN_RECEIVED && aether_tcp_poll(&s, 0, &out) &&
           out.flags == (AETHER_TCP_SYN | AETHER_TCP_ACK) && out.acknowledgement == 701);
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out) && out.sequence == 500);
    p = input(701, 501, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 2);
    assert(s.state == AETHER_TCP_ESTABLISHED);
    p = input(701, 501, AETHER_TCP_FIN | AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 3);
    assert(s.state == AETHER_TCP_CLOSE_WAIT);
    aether_tcp_close(&s);
    assert(aether_tcp_poll(&s, 4, &out) && s.state == AETHER_TCP_LAST_ACK);
    p = input(702, 502, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 5);
    assert(s.state == AETHER_TCP_CLOSED);
    aether_tcp_open(&s, 1000);
    assert(aether_tcp_poll(&s, 0, &out));
    p = input(2000, 1001, AETHER_TCP_SYN | AETHER_TCP_ACK, 0);
    p.window = 0;
    aether_tcp_input(&s, &p, 1);
    assert(aether_tcp_poll(&s, 1, &out));
    assert(aether_tcp_write(&s, (const uint8_t *)"abc", 3) == 3);
    assert(!aether_tcp_ready(&s, 99));
    assert(aether_tcp_poll(&s, 101, &out) && out.sequence == 1001 && out.length == 1 && out.payload[0] == 'a');
    p = input(2001, 1001, AETHER_TCP_ACK, 0); p.window = 2;
    aether_tcp_input(&s, &p, 102);
    assert(aether_tcp_poll(&s, 102, &out) && out.length == 1 && out.payload[0] == 'b');
    p.acknowledgement = 1003; aether_tcp_input(&s, &p, 103);
    assert(aether_tcp_poll(&s, 103, &out) && out.length == 1 && out.payload[0] == 'c');

    p.acknowledgement = 1004; aether_tcp_input(&s, &p, 104);
    aether_tcp_close(&s);
    assert(aether_tcp_poll(&s, 104, &out) && (out.flags & AETHER_TCP_FIN));
    p = input(2001, 1005, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 105);
    assert(s.state == AETHER_TCP_FIN_WAIT_2);
    aether_tcp_expire(&s, 105 + AETHER_TCP_FIN_WAIT_2_TICKS);
    assert(s.state == AETHER_TCP_FAILED);
    test_reorder();
    test_urgent_pointer();
    test_urgent_send();
    test_congestion();
    test_persist();
    test_small_window_opens_after_queued_data();
    test_advertised_mtu();
    test_sack();
    test_sack_discontiguous_loss();
    test_sack_nextseg_fallback_and_rescue();
    test_sack_rto_recovery_barrier();
    test_limited_transmit();
    test_window_scaling();
    test_ecn();
    test_simultaneous_open();
    test_timestamps();

    aether_tcp_open(&s, 9);
    assert(aether_tcp_poll(&s, 0, &out));
    uint64_t now = 0;
    for (unsigned i = 0; i < 7; ++i) {
        now += s.rto;
        (void)aether_tcp_poll(&s, now, &out);
    }
    assert(s.state == AETHER_TCP_FAILED);
    puts("TCP handshake, ECN, wraparound, retransmission, partial ACK and close tests passed");
    return 0;
}
