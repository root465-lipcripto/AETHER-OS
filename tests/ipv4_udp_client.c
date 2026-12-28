#include "include/aether.h"
#include "include/ipv4_udp_protocol.h"

static int exchange(uint64_t service, uint8_t *request, size_t request_size,
                    uint8_t *reply, size_t capacity) {
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, request_size) !=
        (int64_t)request_size) return -1;
    uint64_t sender = 0;
    int64_t size = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)reply, capacity, (uintptr_t)&sender);
    return sender == service ? (int)size : -1;
}

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service)) return 1;
    uint8_t request[7 + AETHER_IPV4_UDP_PAYLOAD_MAX] = {0};
    uint8_t reply[64];
    request[0] = AETHER_IPV4_UDP_BIND;
    request[1] = 0x23; request[2] = 0x28; /* 9000 */
    if (exchange(service, request, 3, reply, sizeof(reply)) != 2 ||
        reply[0] != AETHER_IPV4_UDP_BIND_RESULT || reply[1] != AETHER_UDP_OK) return 1;

    request[0] = AETHER_IPV4_UDP_SEND;
    request[1] = 192; request[2] = 0; request[3] = 2; request[4] = 1;
    request[5] = 0x23; request[6] = 0x29; /* 9001 */
    request[7] = 'P'; request[8] = 'I'; request[9] = 'N'; request[10] = 'G';
    bool sent = false;
    uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 1200;
    while (!sent && (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < deadline) {
        int size = exchange(service, request, 11, reply, sizeof(reply));
        if (size != 2 || reply[0] != AETHER_IPV4_UDP_SEND_RESULT) return 1;
        if (reply[1] == AETHER_UDP_OK) sent = true;
        else if (reply[1] != AETHER_IPV4_UDP_NEIGHBOR_PENDING && reply[1] != AETHER_UDP_INVALID)
            return 1;
        if (!sent) (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (!sent) return 1;

    request[0] = AETHER_IPV4_UDP_RECV;
    deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 1200;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < deadline) {
        int size = exchange(service, request, 1, reply, sizeof(reply));
        if (size < 2 || reply[0] != AETHER_IPV4_UDP_RECV_RESULT) return 1;
        if (reply[1] == AETHER_UDP_OK) {
            if (size != 16 || reply[2] != 192 || reply[3] != 0 || reply[4] != 2 || reply[5] != 1 ||
                reply[6] != 0x23 || reply[7] != 0x29 || reply[10] != 0 || reply[11] != 4 ||
                reply[8] != 0x23 || reply[9] != 0x28 ||
                reply[12] != 'P' || reply[13] != 'O' || reply[14] != 'N' || reply[15] != 'G') return 1;
            uint64_t settle = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 500;
            while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < settle)
                (void)aether_call0(AETHER_SYS_YIELD);
            uint8_t close[] = {AETHER_IPV4_UDP_CLOSE};
            if (exchange(service, close, sizeof(close), reply, sizeof(reply)) != 2 ||
                reply[0] != AETHER_IPV4_UDP_CLOSE_RESULT || reply[1] != AETHER_UDP_OK) return 1;
            aether_write("AETHER IPV4 UDP CLIENT PASS\n", sizeof("AETHER IPV4 UDP CLIENT PASS\n") - 1);
            return 0;
        }
        if (reply[1] != AETHER_UDP_EMPTY) return 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return 1;
}
