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
    CHECK(aether_ipv4_udp_close(&endpoints, 7) == AETHER_UDP_OK);
    CHECK(aether_ipv4_udp_close(&endpoints, 7) == AETHER_UDP_INVALID);
    CHECK(aether_ipv4_udp_port(&endpoints, 7) == 0);
    puts("IPv4 UDP endpoint ownership, bounded receive queue and FIFO passed");
    return 0;
}
