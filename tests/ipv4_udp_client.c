#include "include/aether.h"
#include "udp4_socket.h"

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service)) return 1;
    struct aether_udp4_socket socket = {0};
    if (aether_udp4_bind(&socket, service, 9000) != AETHER_UDP_OK) return 1;
    static const uint8_t server[4] = {192, 0, 2, 1};
    static const uint8_t ping[] = {'P', 'I', 'N', 'G'};
    bool sent = false;
    uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 1200;
    while (!sent && (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < deadline) {
        int status = aether_udp4_send(&socket, server, 9001, ping, sizeof(ping));
        if (status == AETHER_UDP_OK) sent = true;
        else if (status != AETHER_IPV4_UDP_NEIGHBOR_PENDING && status != AETHER_UDP_INVALID)
            return 1;
        if (!sent) (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (!sent) return 1;

    struct aether_udp4_datagram datagram;
    deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 1200;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < deadline) {
        int status = aether_udp4_receive(&socket, &datagram);
        if (status == AETHER_UDP_OK) {
            if (datagram.source[0] != 192 || datagram.source[1] != 0 || datagram.source[2] != 2 ||
                datagram.source[3] != 1 || datagram.source_port != 9001 ||
                datagram.destination_port != 9000 || datagram.length != 4 ||
                datagram.payload[0] != 'P' || datagram.payload[1] != 'O' ||
                datagram.payload[2] != 'N' || datagram.payload[3] != 'G') return 1;
            uint64_t settle = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 500;
            while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < settle)
                (void)aether_call0(AETHER_SYS_YIELD);
            if (aether_udp4_close(&socket) != AETHER_UDP_OK) return 1;
            aether_write("AETHER IPV4 UDP CLIENT PASS\n", sizeof("AETHER IPV4 UDP CLIENT PASS\n") - 1);
            return 0;
        }
        if (status != AETHER_UDP_EMPTY) return 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return 1;
}
