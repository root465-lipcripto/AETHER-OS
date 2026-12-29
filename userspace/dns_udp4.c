#include "dns.h"
#include "udp4_socket.h"
#include "include/aether.h"

static bool same4(const uint8_t a[4], const uint8_t b[4]) {
    for (unsigned i = 0; i < 4; ++i) if (a[i] != b[i]) return false;
    return true;
}

enum aether_dns_status aether_dns_resolve_aaaa_ipv4(uint64_t service,
    const uint8_t server[4], uint16_t local_port, uint16_t id, const char *name,
    uint64_t timeout_ticks, struct aether_dns_answers *answers,
    struct aether_dns_stats *stats) {
    uint8_t packet[AETHER_DNS_MAX_MESSAGE];
    struct aether_udp4_socket socket = {0};
    if (stats) stats->ignored = 0;
    if (!service || !server || !local_port || !name || !timeout_ticks || !answers)
        return AETHER_DNS_INVALID;
    answers->count = 0;
    answers->ttl = 0;
    size_t length = aether_dns_query_aaaa(name, id, packet, sizeof(packet));
    if (!length) return AETHER_DNS_INVALID;
    int result = aether_udp4_bind(&socket, service, local_port);
    if (result == AETHER_UDP_BUSY) return AETHER_DNS_BUSY;
    if (result != AETHER_UDP_OK) return AETHER_DNS_TRANSPORT;
    enum aether_dns_status status = AETHER_DNS_TRANSPORT;
    if (aether_udp4_send(&socket, server, 53, packet, length) != AETHER_UDP_OK)
        goto close;
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started >= timeout_ticks) {
            status = AETHER_DNS_TIMEOUT;
            break;
        }
        struct aether_udp4_datagram datagram;
        result = aether_udp4_receive(&socket, &datagram);
        if (result == AETHER_UDP_EMPTY) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result != AETHER_UDP_OK) break;
        bool valid = same4(datagram.source, server) && datagram.source_port == 53 &&
            datagram.destination_port == local_port && datagram.length <= sizeof(packet);
        if (valid) {
            for (size_t i = 0; i < datagram.length; ++i) packet[i] = datagram.payload[i];
            status = aether_dns_parse_aaaa(packet, datagram.length, name, id, answers);
            if (status != AETHER_DNS_MISMATCH && status != AETHER_DNS_INVALID) break;
        }
        if (stats && stats->ignored != UINT32_MAX) ++stats->ignored;
    }
close:
    if (aether_udp4_close(&socket) != AETHER_UDP_OK) return AETHER_DNS_TRANSPORT;
    return status;
}
