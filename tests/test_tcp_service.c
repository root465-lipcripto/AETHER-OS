#include "tcp_service.h"
#include "include/aether.h"
#include "include/tcp_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

bool aether_ipv6_unicast(const uint8_t address[16]) { (void)address; return true; }
unsigned aether_ipv6_route(const struct aether_router_state *routers,
    const struct aether_slaac *slaac, const uint8_t link_local[16],
    const uint8_t destination[16], uint64_t now, uint8_t source[16], uint8_t next_hop[16]) {
    (void)routers; (void)slaac; (void)link_local; (void)destination; (void)now;
    (void)source; (void)next_hop; return AETHER_ROUTE_NO_ROUTE;
}

int main(void) {
    const struct aether_router_state routers = {0};
    const struct aether_slaac slaac = {0};
    const uint8_t local[16] = {0};
    uint8_t message[2] = {AETHER_TCP_WRITE, 'x'};
    uint8_t reply[64];

    assert(aether_tcp_service_command(1, message, sizeof(message), &routers, &slaac,
                                      local, 0, reply) == 4);
    assert(reply[0] == AETHER_TCP_WRITE_RESULT && reply[1] == AETHER_TCP_NO_STREAM &&
           reply[2] == 0 && reply[3] == 0);
    message[0] = AETHER_TCP_WRITE_URGENT;
    assert(aether_tcp_service_command(1, message, sizeof(message), &routers, &slaac,
                                      local, 0, reply) == 4);
    assert(reply[0] == AETHER_TCP_WRITE_URGENT_RESULT && reply[1] == AETHER_TCP_NO_STREAM &&
           reply[2] == 0 && reply[3] == 0);
    message[0] = AETHER_TCP_STATUS;
    assert(aether_tcp_service_command(1, message, 1, &routers, &slaac,
                                      local, 0, reply) == 7);
    assert(reply[0] == AETHER_TCP_STATUS_RESULT && reply[1] == AETHER_TCP_NO_STREAM &&
           reply[2] == AETHER_TCP_CLOSED && !reply[3] && !reply[4] && !reply[5] && !reply[6]);
    puts("TCP service preserves fixed response lengths for missing streams");
    return 0;
}
