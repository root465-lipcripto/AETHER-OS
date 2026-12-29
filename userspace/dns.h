#ifndef AETHER_DNS_H
#define AETHER_DNS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_DNS_MAX_MESSAGE 1232u
#define AETHER_DNS_EDNS_UDP_PAYLOAD AETHER_DNS_MAX_MESSAGE
#define AETHER_DNS_MAX_TCP_MESSAGE 65535u
#define AETHER_DNS_MAX_ADDRESSES 4u
#define AETHER_DNS_MAX_ALIASES 8u

enum aether_dns_status {
    AETHER_DNS_OK, AETHER_DNS_INVALID, AETHER_DNS_MISMATCH, AETHER_DNS_TRUNCATED,
    AETHER_DNS_NXDOMAIN, AETHER_DNS_SERVER_ERROR, AETHER_DNS_NO_DATA, AETHER_DNS_ALIAS_LIMIT,
    AETHER_DNS_TIMEOUT, AETHER_DNS_TRANSPORT, AETHER_DNS_NO_SERVER,
    AETHER_DNS_BUSY, AETHER_DNS_NO_ENTROPY
};
struct aether_dns_answers {
    uint8_t addresses[AETHER_DNS_MAX_ADDRESSES][16];
    size_t count;
    uint32_t ttl;
};
/* Builds a recursive IN AAAA query. Returns zero for invalid names or capacity. */
size_t aether_dns_query_aaaa(const char *name, uint16_t id, uint8_t *out, size_t capacity);
/* Validates the transaction and question, then follows bounded CNAME chains. */
enum aether_dns_status aether_dns_parse_aaaa(const uint8_t *packet, size_t length,
    const char *name, uint16_t id, struct aether_dns_answers *answers);
struct aether_dns_stats { unsigned ignored; };
/* Uses a temporary queued UDP binding. The caller supplies a server, unused
   local port and transaction ID. Timeout is in clock ticks. */
enum aether_dns_status aether_dns_resolve_aaaa(uint64_t service, const uint8_t server[16],
    uint16_t local_port, uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
/* Resolves AAAA over IPv4 UDP through the Ring 3 IPv4 endpoint service. */
enum aether_dns_status aether_dns_resolve_aaaa_ipv4(uint64_t service, const uint8_t server[4],
    uint16_t local_port, uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
/* Tries UDP first, then TCP when the UDP reply has the TC bit set.
   The timeout applies separately to each transport. */
enum aether_dns_status aether_dns_resolve_aaaa_with_tcp(uint64_t service, const uint8_t server[16],
    uint16_t local_port, uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
/* Tries the currently advertised RDNSS servers in order. The timeout applies
   to each server. The caller still supplies an unused port and transaction ID. */
enum aether_dns_status aether_dns_resolve_aaaa_auto(uint64_t service, uint16_t local_port,
    uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
/* Expands single-label names with advertised search suffixes, then tries
   the bare name. Names containing a dot are queried as supplied. */
enum aether_dns_status aether_dns_resolve_aaaa_search(uint64_t service, uint16_t local_port,
    uint16_t id, const char *name, uint64_t timeout_ticks,
    struct aether_dns_answers *answers, struct aether_dns_stats *stats);
/* Uses the system random source for a transaction ID and ephemeral port.
   Resolves search names using advertised servers and retries port collisions. */
enum aether_dns_status aether_dns_resolve_aaaa_system(uint64_t service, const char *name,
    uint64_t timeout_ticks, struct aether_dns_answers *answers, struct aether_dns_stats *stats);
#endif
