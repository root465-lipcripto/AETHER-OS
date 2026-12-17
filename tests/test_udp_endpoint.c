#include "udp_test_syscalls.h"
#include "udp_endpoint.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct aether_udp_endpoints endpoints;
static struct aether_udp_outgoing outgoing;
static uint8_t message[64], reply[64], payload[AETHER_UDP_QUEUED_MAX];
static uint64_t live = 6;
static unsigned sends;
int64_t udp_test_call1(uint64_t number, uint64_t owner) {
    assert(number == AETHER_SYS_IPC_PEER_ALIVE);
    return owner < 64 && (live & (UINT64_C(1) << owner)) ? 1 : -AETHER_EBADF;
}
int64_t udp_test_call3(uint64_t number, uint64_t owner, uint64_t pointer, uint64_t size) {
    assert(number == AETHER_SYS_IPC_SEND && owner == 1 && pointer && size >= 21);
    ++sends;
    return (int64_t)size;
}
static size_t command(uint64_t owner, size_t size, uint64_t now, unsigned status, bool expected_commit) {
    bool commit = false;
    size_t n = aether_udp_command(&endpoints, owner, message, size, now, reply, &outgoing, &commit);
    assert(n >= 2 && n <= 64 && reply[0] == message[0] + 1 && reply[1] == status);
    assert(commit == expected_commit);
    return n;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
int main(void) {
    message[0] = AETHER_UDP_BIND_QUEUED;
    put16(message + 1, 40000);
    command(1, 3, 0, AETHER_UDP_OK, false);
    command(2, 3, 0, AETHER_UDP_BUSY, false);
    message[0] = AETHER_UDP_BEGIN;
    memset(message + 1, 0, 20);
    message[1] = 0x20; message[16] = 1;
    put16(message + 17, 9000); put16(message + 19, 2);
    command(2, 21, 0, AETHER_UDP_INVALID, false);
    command(1, 21, 0, AETHER_UDP_OK, false);
    message[0] = AETHER_UDP_CHUNK;
    put16(message + 1, 0); message[3] = 42; message[4] = 43;
    command(2, 5, 0, AETHER_UDP_INVALID, false);
    command(1, 5, 0, AETHER_UDP_OK, false);
    message[0] = AETHER_UDP_COMMIT;
    command(1, 1, 0, AETHER_UDP_OK, true);
    assert(outgoing.source_port == 40000 && outgoing.destination_port == 9000 &&
           outgoing.length == 2 && outgoing.payload[0] == 42 && outgoing.payload[1] == 43);
    message[0] = AETHER_UDP_BEGIN;
    command(1, 21, 1, AETHER_UDP_OK, false);
    message[0] = AETHER_UDP_CANCEL;
    command(1, 1, 1 + 30 * AETHER_CLOCK_HZ, AETHER_UDP_EMPTY, false);
    message[0] = AETHER_UDP_BEGIN;
    put16(message + 19, 0);
    command(1, 21, 4000, AETHER_UDP_OK, false);
    message[0] = AETHER_UDP_COMMIT;
    command(1, 1, 4000, AETHER_UDP_OK, true);
    assert(outgoing.length == 0);
    struct aether_udp_packet packet = {.source = {0x20, 1}, .source_port = 9000,
        .destination_port = 40000, .payload = payload, .length = sizeof(payload)};
    for (size_t i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)i;
    aether_udp_deliver(&endpoints, &packet);
    payload[0] = 99;
    aether_udp_deliver(&endpoints, &packet);
    for (unsigned i = 2; i <= AETHER_UDP_RX_QUEUE_CAPACITY; ++i) {
        payload[0] = (uint8_t)i;
        packet.source_port = (uint16_t)(9000 + i);
        aether_udp_deliver(&endpoints, &packet);
    }
    message[0] = AETHER_UDP_RECV;
    assert(command(1, 1, 4000, AETHER_UDP_OK, false) == 24);
    command(2, 1, 4000, AETHER_UDP_INVALID, false);
    message[0] = AETHER_UDP_READ;
    put16(message + 1, 0);
    assert(command(1, 3, 4000, AETHER_UDP_OK, false) == 64 && reply[4] == 0);
    put16(message + 1, AETHER_UDP_QUEUED_MAX + 1);
    command(1, 3, 4000, AETHER_UDP_OFFSET, false);
    message[0] = AETHER_UDP_RELEASE;
    command(1, 1, 4000, AETHER_UDP_OK, false);
    /* A freed slot wraps around while the older datagrams remain ordered. */
    payload[0] = 77; packet.source_port = 9077;
    aether_udp_deliver(&endpoints, &packet);
    const uint8_t expected[] = {99, 2, 3, 77};
    for (unsigned i = 0; i < sizeof(expected); ++i) {
        message[0] = AETHER_UDP_RECV;
        command(1, 1, 4000, AETHER_UDP_OK, false);
        unsigned port = (unsigned)reply[18] << 8 | reply[19];
        assert(port == (i == 0 ? 9000 : i == 3 ? 9077 : 9001 + i));
        message[0] = AETHER_UDP_READ; put16(message + 1, 0);
        command(1, 3, 4000, AETHER_UDP_OK, false);
        assert(reply[4] == expected[i]);
        message[0] = AETHER_UDP_RELEASE;
        command(1, 1, 4000, AETHER_UDP_OK, false);
    }
    message[0] = AETHER_UDP_RECV;
    command(1, 1, 4000, AETHER_UDP_EMPTY, false);
    assert(aether_udp_close(&endpoints, 1) == AETHER_UDP_OK);
    assert(aether_udp_bind(&endpoints, 1, 40000) == AETHER_UDP_OK);
    packet.length = 5;
    aether_udp_deliver(&endpoints, &packet);
    assert(sends == 1);
    live &= ~(UINT64_C(1) << 1);
    assert(aether_udp_bind(&endpoints, 2, 40000) == AETHER_UDP_OK);
    puts("UDP endpoint ownership, staging, expiry and queue tests passed");
    return 0;
}
