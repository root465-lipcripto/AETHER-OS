#include "include/aether.h"
#include "udp4_socket.h"
#include "dns.h"

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service)) return 1;
    struct aether_udp4_socket socket = {0};
    if (aether_udp4_bind(&socket, service, 9000) != AETHER_UDP_OK) {
        aether_write("AETHER IPV4 UDP BIND FAILED\n", sizeof("AETHER IPV4 UDP BIND FAILED\n") - 1);
        return 1;
    }
    static const uint8_t server[4] = {192, 0, 2, 1};
    static uint8_t ping[AETHER_IPV4_UDP_QUEUED_MAX];
    for (unsigned i = 0; i < sizeof(ping); ++i) ping[i] = (uint8_t)(i % 251u);
    uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 6000;
    for (;;) {
        int status = aether_udp4_send(&socket, server, 9001, ping, sizeof(ping));
        if (status == AETHER_UDP_OK) break;
        if (status != AETHER_UDP_INVALID && status != AETHER_UDP_NO_ROUTE) {
            aether_write("AETHER IPV4 UDP SEND FAILED\n", sizeof("AETHER IPV4 UDP SEND FAILED\n") - 1);
            return 1;
        }
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) >= deadline) {
            aether_write("AETHER IPV4 UDP SEND TIMEOUT\n", sizeof("AETHER IPV4 UDP SEND TIMEOUT\n") - 1);
            return 1;
        }
        (void)aether_call0(AETHER_SYS_YIELD);
    }

    struct aether_udp4_datagram datagram;
    deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 6000;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < deadline) {
        int status = aether_udp4_receive(&socket, &datagram);
        if (status == AETHER_UDP_OK) {
            if (datagram.source[0] != 192 || datagram.source[1] != 0 || datagram.source[2] != 2 ||
                datagram.source[3] != 1 || datagram.source_port != 9001 ||
                datagram.destination_port != 9000 || datagram.length != sizeof(ping)) return 1;
            for (unsigned i = 0; i < sizeof(ping); ++i)
                if (datagram.payload[i] != ping[i]) return 1;
            uint64_t settle = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 500;
            while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) < settle)
                (void)aether_call0(AETHER_SYS_YIELD);
            if (aether_udp4_close(&socket) != AETHER_UDP_OK) return 1;
            static const uint8_t dns_server[4] = {192, 0, 2, 53};
            struct aether_dns_answers answers;
            struct aether_dns_stats stats;
            enum aether_dns_status dns_status = aether_dns_resolve_aaaa_ipv4(
                service, dns_server, 40001, 0x1234, "example.test", 500,
                &answers, &stats);
            static const uint8_t expected[16] = {
                0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                0, 0, 0, 0, 0, 0, 0, 0x42
            };
            if (dns_status != AETHER_DNS_OK || answers.count != 1 || answers.ttl != 60) return 1;
            for (unsigned i = 0; i < sizeof(expected); ++i)
                if (answers.addresses[0][i] != expected[i]) return 1;
            aether_write("AETHER IPV4 UDP CLIENT PASS\n", sizeof("AETHER IPV4 UDP CLIENT PASS\n") - 1);
            aether_write("AETHER IPV4 DNS CLIENT PASS\n", sizeof("AETHER IPV4 DNS CLIENT PASS\n") - 1);
            return 0;
        }
        if (status != AETHER_UDP_EMPTY) {
            aether_write("AETHER IPV4 UDP RECEIVE FAILED\n", sizeof("AETHER IPV4 UDP RECEIVE FAILED\n") - 1);
            return 1;
        }
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    aether_write("AETHER IPV4 UDP RECEIVE TIMEOUT\n", sizeof("AETHER IPV4 UDP RECEIVE TIMEOUT\n") - 1);
    return 1;
}
