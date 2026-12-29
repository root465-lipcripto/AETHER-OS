#include "ipv4_udp_endpoint.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expression) do { if (!(expression)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
    return 1; \
} } while (0)

int main(void) {
    struct aether_ipv4_udp_endpoints endpoints = {0};
    const uint8_t payload[] = {0, 1, 2, 0xff};
    struct aether_ipv4_udp_packet incoming = {
        .source = {192, 0, 2, 1}, .destination = {192, 0, 2, 42},
        .source_port = 53, .destination_port = 9000,
        .payload = payload, .length = sizeof(payload)
    };
    struct aether_ipv4_udp_received received;
    CHECK(aether_ipv4_udp_bind(&endpoints, 7, 0) == AETHER_UDP_INVALID);
    CHECK(aether_ipv4_udp_bind(&endpoints, 0, 9000) == AETHER_UDP_INVALID);
    CHECK(aether_ipv4_udp_bind(&endpoints, 7, 9000) == AETHER_UDP_OK);
    CHECK(aether_ipv4_udp_port(&endpoints, 7) == 9000);
    CHECK(aether_ipv4_udp_bind(&endpoints, 7, 9001) == AETHER_UDP_BUSY);
    CHECK(aether_ipv4_udp_bind(&endpoints, 8, 9000) == AETHER_UDP_BUSY);
    for (unsigned i = 0; i < AETHER_IPV4_UDP_RX_CAPACITY + 1; ++i)
        aether_ipv4_udp_deliver(&endpoints, &incoming);
    for (unsigned i = 0; i < AETHER_IPV4_UDP_RX_CAPACITY; ++i) {
        CHECK(aether_ipv4_udp_receive(&endpoints, 7, &received));
        CHECK(received.source[0] == 192 && received.source[3] == 1);
        CHECK(received.source_port == 53 && received.destination_port == 9000);
        CHECK(received.length == sizeof(payload) && !memcmp(received.data, payload, sizeof(payload)));
    }
    CHECK(!aether_ipv4_udp_receive(&endpoints, 7, &received));
    uint8_t request[64] = {0}, reply[64], large[AETHER_IPV4_UDP_QUEUED_MAX];
    struct aether_ipv4_udp_outgoing outgoing;
    bool commit = false;
    for (unsigned i = 0; i < sizeof(large); ++i) large[i] = (uint8_t)(i % 251u);
    request[0] = AETHER_IPV4_UDP_BIND_QUEUED; request[1] = 0x23; request[2] = 0x29;
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 3, 1, reply, &outgoing, &commit) == 2);
    CHECK(reply[1] == AETHER_UDP_OK && !commit);
    request[0] = AETHER_IPV4_UDP_BEGIN; request[1] = 192; request[2] = 0; request[3] = 2;
    request[4] = 1; request[5] = 0x23; request[6] = 0x2a;
    request[7] = (uint8_t)(sizeof(large) >> 8); request[8] = (uint8_t)sizeof(large);
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 9, 2, reply, &outgoing, &commit) == 2 &&
          reply[1] == AETHER_UDP_OK);
    for (unsigned offset = 0; offset < sizeof(large); offset += AETHER_UDP_CHUNK_MAX) {
        unsigned count = sizeof(large) - offset;
        if (count > AETHER_UDP_CHUNK_MAX) count = AETHER_UDP_CHUNK_MAX;
        request[0] = AETHER_IPV4_UDP_CHUNK; request[1] = (uint8_t)(offset >> 8);
        request[2] = (uint8_t)offset; memcpy(request + 3, large + offset, count);
        CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 3 + count, 3 + offset,
                                      reply, &outgoing, &commit) == 2 && reply[1] == AETHER_UDP_OK);
    }
    request[0] = AETHER_IPV4_UDP_COMMIT;
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 1, 100, reply, &outgoing, &commit) == 2 &&
          reply[1] == AETHER_UDP_OK && commit && outgoing.length == sizeof(large) &&
          !memcmp(outgoing.payload, large, sizeof(large)));
    incoming.destination_port = 9001; incoming.source_port = 9000;
    incoming.payload = large; incoming.length = sizeof(large);
    aether_ipv4_udp_deliver(&endpoints, &incoming);
    request[0] = AETHER_IPV4_UDP_RECV;
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 1, 101, reply, &outgoing, &commit) == 12 &&
          reply[1] == AETHER_UDP_OK && ((unsigned)reply[10] << 8 | reply[11]) == sizeof(large));
    request[0] = AETHER_IPV4_UDP_READ; request[1] = 4; request[2] = 0x94;
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 3, 102, reply, &outgoing, &commit) == 64 &&
          reply[1] == AETHER_UDP_OK && reply[2] == 4 && reply[3] == 0x94 &&
          !memcmp(reply + 4, large + 1172, 60));
    request[0] = AETHER_IPV4_UDP_RELEASE;
    CHECK(aether_ipv4_udp_command(&endpoints, 8, request, 1, 103, reply, &outgoing, &commit) == 2 &&
          reply[1] == AETHER_UDP_OK);
    CHECK(aether_ipv4_udp_close(&endpoints, 8) == AETHER_UDP_OK);
    CHECK(aether_ipv4_udp_close(&endpoints, 7) == AETHER_UDP_OK);
    CHECK(aether_ipv4_udp_close(&endpoints, 7) == AETHER_UDP_INVALID);
    CHECK(aether_ipv4_udp_port(&endpoints, 7) == 0);
    puts("IPv4 UDP endpoint ownership, FIFO and 1232-byte staged datagram passed");
    return 0;
}
