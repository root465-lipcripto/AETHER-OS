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
int main(void) {
    static struct aether_tcp_stream s;
    struct aether_tcp_segment out, p;
    aether_tcp_open(&s, UINT32_MAX - 1);
    assert(aether_tcp_poll(&s, 0, &out) && out.flags == AETHER_TCP_SYN && out.sequence == UINT32_MAX - 1);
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
    assert(s.tx_offset == 2 && s.flight && s.flight_length == 2);
    assert(aether_tcp_poll(&s, 322, &out) && out.sequence == 1 && out.length == 2 &&
           !memcmp(out.payload, "cd", 2));
    p.acknowledgement = 3; aether_tcp_input(&s, &p, 323);
    assert(aether_tcp_poll(&s, 324, &out) && out.sequence == 3 && out.length == 4);
    p.acknowledgement = 7; aether_tcp_input(&s, &p, 325);
    assert(!s.tx_length);
    p = input(102, 7, AETHER_TCP_ACK, "bad");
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
    assert(aether_tcp_poll(&s, 100, &out) && out.sequence == 1000 && !out.length);
    p = input(2001, 1001, AETHER_TCP_ACK, 0); p.window = 2;
    aether_tcp_input(&s, &p, 101);
    assert(aether_tcp_poll(&s, 101, &out) && out.length == 2);
    p.acknowledgement = 1003; aether_tcp_input(&s, &p, 102);
    assert(aether_tcp_poll(&s, 102, &out) && out.length == 1 && out.payload[0] == 'c');

    p.acknowledgement = 1004; aether_tcp_input(&s, &p, 103);
    aether_tcp_close(&s);
    assert(aether_tcp_poll(&s, 103, &out) && (out.flags & AETHER_TCP_FIN));
    p = input(2001, 1005, AETHER_TCP_ACK, 0); aether_tcp_input(&s, &p, 104);
    assert(s.state == AETHER_TCP_FIN_WAIT_2);
    aether_tcp_expire(&s, 104 + AETHER_TCP_FIN_WAIT_2_TICKS);
    assert(s.state == AETHER_TCP_FAILED);

    aether_tcp_open(&s, 9);
    assert(aether_tcp_poll(&s, 0, &out));
    uint64_t now = 0;
    for (unsigned i = 0; i < 7; ++i) {
        now += s.rto;
        (void)aether_tcp_poll(&s, now, &out);
    }
    assert(s.state == AETHER_TCP_FAILED);
    puts("TCP handshake, wraparound, retransmission, partial ACK and close tests passed");
    return 0;
}
