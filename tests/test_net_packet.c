#include "net_packet.h"

#include <stdio.h>

int test_ipv6_cases(void);

int main(void) {
    if (!aether_net_packet_test() || !aether_ipv6_packet_test() || test_ipv6_cases()) {
        fputs("network packet tests failed\n", stderr);
        return 1;
    }
    const uint8_t odd_length_data[] = {0x12u, 0x34u, 0x56u};
    if (aether_internet_checksum(odd_length_data,
                                 sizeof(odd_length_data)) != 0x97cbu) {
        fputs("odd-length Internet checksum test failed\n", stderr);
        return 1;
    }
    struct aether_ethernet_frame ethernet = {0};
    struct aether_ipv4_packet ipv4;
    if (aether_ethernet_parse(0, AETHER_ETHERNET_HEADER_SIZE, &ethernet) ||
        aether_ethernet_parse(odd_length_data, sizeof(odd_length_data), 0) ||
        aether_ipv4_parse(0, &ipv4) ||
        aether_ipv4_parse(&ethernet, 0)) {
        fputs("null packet argument test failed\n", stderr);
        return 1;
    }
    puts("Ethernet II, IPv4 and IPv6 packet tests passed");
    return 0;
}
