#include "udp4_socket.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
    return 1; \
} } while (0)

static uint8_t sent[64], reply[64];
static size_t sent_size, reply_size;
static uint64_t reply_owner = 17, ticks;
static int again_count;
static uint8_t send_statuses[4];
static unsigned send_status_count, send_status_index;
static uint8_t receive_status;

static uint16_t read16(const uint8_t *bytes) {
    return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

int64_t udp4_test_call0(uint64_t number) {
    if (number == AETHER_SYS_CLOCK_TICKS) return (int64_t)ticks;
    if (number == AETHER_SYS_YIELD) { ++ticks; return 0; }
    return -1;
}

int64_t udp4_test_call3(uint64_t number, uint64_t arg1, uint64_t arg2, uint64_t arg3) {
    if (number == AETHER_SYS_IPC_SEND) {
        if (again_count) { --again_count; return -AETHER_EAGAIN; }
        if (arg1 != reply_owner || arg3 > sizeof(sent)) return -1;
        sent_size = (size_t)arg3;
        memcpy(sent, (const void *)(uintptr_t)arg2, sent_size);
        if (!sent_size) return 0;
        reply[1] = AETHER_UDP_OK;
        reply_size = 2;
        switch (sent[0]) {
        case AETHER_IPV4_UDP_BIND_QUEUED: reply[0] = AETHER_IPV4_UDP_BIND_QUEUED_RESULT; break;
        case AETHER_IPV4_UDP_BIND: reply[0] = AETHER_IPV4_UDP_BIND_RESULT; break;
        case AETHER_IPV4_UDP_CLOSE: reply[0] = AETHER_IPV4_UDP_CLOSE_RESULT; break;
        case AETHER_IPV4_UDP_SEND:
            reply[0] = AETHER_IPV4_UDP_SEND_RESULT;
            if (send_status_index < send_status_count) reply[1] = send_statuses[send_status_index++];
            else reply[1] = send_status_count ? send_statuses[send_status_count - 1] : AETHER_UDP_OK;
            break;
        case AETHER_IPV4_UDP_RECV:
            reply[0] = AETHER_IPV4_UDP_RECV_RESULT;
            reply[1] = receive_status;
            if (receive_status == AETHER_UDP_OK) {
                reply[2] = 192; reply[3] = 0; reply[4] = 2; reply[5] = 1;
                reply[6] = 0x23; reply[7] = 0x29;
                reply[8] = 0x23; reply[9] = 0x28;
                reply[10] = 0; reply[11] = 3;
                reply_size = 12;
            }
            break;
        case AETHER_IPV4_UDP_READ:
            reply[0] = AETHER_IPV4_UDP_READ_RESULT;
            reply[1] = AETHER_UDP_OK; reply[2] = 0; reply[3] = 0;
            reply[4] = 'o'; reply[5] = 'k'; reply[6] = '!'; reply_size = 7;
            break;
        case AETHER_IPV4_UDP_RELEASE:
            reply[0] = AETHER_IPV4_UDP_RELEASE_RESULT; break;
        default: return -1;
        }
        return (int64_t)sent_size;
    }
    if (number == AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM) {
        if (arg2 > sizeof(reply) || reply_size > arg2) return -1;
        memcpy((void *)(uintptr_t)arg1, reply, reply_size);
        *(uint64_t *)(uintptr_t)arg3 = reply_owner;
        return (int64_t)reply_size;
    }
    return -1;
}

int main(void) {
    struct aether_udp4_socket socket = {0};
    const uint8_t remote[4] = {192, 0, 2, 1};
    struct aether_udp4_datagram datagram;
    static const uint8_t payload[] = {'P', 'I', 'N', 'G'};
    CHECK(aether_udp4_send(&socket, remote, 9001, payload, sizeof(payload)) == AETHER_UDP_INVALID);
    CHECK(aether_udp4_bind(&socket, 17, 9000) == AETHER_UDP_OK);
    CHECK(sent[0] == AETHER_IPV4_UDP_BIND_QUEUED && read16(sent + 1) == 9000);
    CHECK(aether_udp4_bind(&socket, 17, 9000) == AETHER_UDP_INVALID);
    again_count = 2;
    send_statuses[0] = AETHER_IPV4_UDP_NEIGHBOR_PENDING;
    send_statuses[1] = AETHER_UDP_OK;
    send_status_count = 2;
    send_status_index = 0;
    CHECK(aether_udp4_send(&socket, remote, 9001, payload, sizeof(payload)) == AETHER_UDP_OK);
    CHECK(ticks == 3 && send_status_index == 2 && sent_size == 11 && sent[0] == AETHER_IPV4_UDP_SEND);
    CHECK(!memcmp(sent + 1, remote, 4) && read16(sent + 5) == 9001 &&
          !memcmp(sent + 7, payload, sizeof(payload)));
    send_statuses[0] = AETHER_IPV4_UDP_NEIGHBOR_PENDING;
    send_status_count = 1;
    send_status_index = 0;
    CHECK(aether_udp4_send(&socket, remote, 9001, payload, sizeof(payload)) == AETHER_UDP_TIMEOUT);
    CHECK(send_status_index == 1 && ticks == 103);
    CHECK(aether_udp4_send(&socket, remote, 9001, payload, AETHER_IPV4_UDP_QUEUED_MAX + 1) ==
          AETHER_UDP_INVALID);
    receive_status = AETHER_UDP_OK;
    CHECK(aether_udp4_receive(&socket, &datagram) == AETHER_UDP_OK);
    CHECK(datagram.source[0] == 192 && datagram.source[3] == 1);
    CHECK(datagram.source_port == 9001 && datagram.destination_port == 9000 &&
          datagram.length == 3 && !memcmp(datagram.payload, "ok!", 3));
    receive_status = AETHER_UDP_EMPTY;
    CHECK(aether_udp4_receive(&socket, &datagram) == AETHER_UDP_EMPTY);
    CHECK(aether_udp4_close(&socket) == AETHER_UDP_OK && !socket.bound);
    CHECK(aether_udp4_close(&socket) == AETHER_UDP_INVALID);
    puts("IPv4 UDP socket IPC encoding, statuses and datagram validation passed");
    return 0;
}
