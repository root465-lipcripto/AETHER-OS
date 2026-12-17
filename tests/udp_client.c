#include "include/aether.h"
#include "include/udp_protocol.h"
#include "include/router_protocol.h"

static int receive(uint64_t service, uint8_t *buffer, size_t capacity) {
    uint64_t sender = 0;
    int64_t size = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)buffer,
                                capacity, (uintptr_t)&sender);
    return sender == service ? (int)size : -1;
}
static int send_request(uint64_t service, uint8_t *message, size_t size, uint8_t op, uint8_t status) {
    uint8_t reply[64];
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)message, size) != (int64_t)size) return 1;
    return receive(service, reply, sizeof(reply)) != 2 || reply[0] != op || reply[1] != status;
}
int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return 1;
    uint8_t bind[] = {AETHER_UDP_BIND, 0x9c, 0x40};
    if (send_request(service, bind, sizeof(bind), AETHER_UDP_BIND_RESULT, AETHER_UDP_OK) ||
        send_request(service, bind, sizeof(bind), AETHER_UDP_BIND_RESULT, AETHER_UDP_BUSY)) return 1;
    struct aether_route_query route = {.operation = AETHER_ROUTE_QUERY,
        .destination = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1}};
    struct aether_route_result result;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&route, sizeof(route)) != sizeof(route) ||
            receive(service, (uint8_t *)&result, sizeof(result)) != sizeof(result) ||
            result.operation != AETHER_ROUTE_RESULT) return 1;
        if (result.status == AETHER_ROUTE_STATUS_OK) break;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 500);
    if (result.status != AETHER_ROUTE_STATUS_OK) return 1;
    uint8_t send[] = {AETHER_UDP_SEND, 0x20, 1, 0x0d, 0xb8, 0, 1,
                      [16] = 1, [17] = 0x23, 0x28, 'h', 'e', 'l', 'l', 'o'};
    if (send_request(service, send, sizeof(send), AETHER_UDP_SEND_RESULT, AETHER_UDP_OK)) return 1;
    aether_write("AETHER UDP SEND PASS\n", 21);
    uint8_t incoming[64];
    int size = receive(service, incoming, sizeof(incoming));
    if (size != 26 || incoming[0] != AETHER_UDP_DATAGRAM || incoming[1] != 0x20 ||
        incoming[6] != 1 || incoming[16] != 1 || incoming[17] != 0x23 || incoming[18] != 0x28 ||
        incoming[19] != 0x9c || incoming[20] != 0x40 ||
        incoming[21] != 'w' || incoming[22] != 'o' || incoming[23] != 'r' ||
        incoming[24] != 'l' || incoming[25] != 'd') return 1;
    uint8_t close[] = {AETHER_UDP_CLOSE};
    if (send_request(service, close, sizeof(close), AETHER_UDP_CLOSE_RESULT, AETHER_UDP_OK)) return 1;
    aether_write("AETHER UDP CLIENT PASS\n", 23);
    return 0;
}
