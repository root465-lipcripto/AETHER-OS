#include "dns.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t packet[AETHER_DNS_MAX_TCP_MESSAGE + 1], query[512], padding[AETHER_DNS_MAX_TCP_MESSAGE];
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static size_t record(size_t at, unsigned owner, unsigned type, unsigned ttl,
                     const uint8_t *data, unsigned size) {
    put16(packet + at, 0xc000u | owner);
    put16(packet + at + 2, type); put16(packet + at + 4, 1);
    packet[at + 6] = packet[at + 7] = 0;
    put16(packet + at + 8, ttl); put16(packet + at + 10, size);
    memcpy(packet + at + 12, data, size);
    return at + 12 + size;
}
int main(void) {
    struct aether_dns_answers a;
    size_t q = aether_dns_query_aaaa("Example.TEST.", 0x1234, query, sizeof(query));
    assert(q == 30 && query[12] == 7 && !memcmp(query + 13, "example", 7));
    assert(!aether_dns_query_aaaa("a..b", 1, query, sizeof(query)));
    assert(!aether_dns_query_aaaa("example", 1, query, 16));
    char long_label[65]; memset(long_label, 'a', 64); long_label[64] = 0;
    assert(!aether_dns_query_aaaa(long_label, 1, query, sizeof(query)));
    memcpy(packet, query, q);
    put16(packet + 2, 0x8180); put16(packet + 6, 2);
    const uint8_t alias[] = {5, 'a', 'l', 'i', 'a', 's', 0xc0, 20};
    size_t alias_offset = q + 12;
    size_t n = record(q, 12, 5, 60, alias, sizeof(alias));
    uint8_t address[16] = {0x20, 1, 0x0d, 0xb8, [15] = 42};
    n = record(n, (unsigned)alias_offset, 28, 120, address, sizeof(address));
    assert(aether_dns_parse_aaaa(packet, n, "EXAMPLE.test", 0x1234, &a) == AETHER_DNS_OK);
    assert(a.count == 1 && a.ttl == 60 && !memcmp(a.addresses[0], address, 16));
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 1, &a) == AETHER_DNS_MISMATCH);
    assert(aether_dns_parse_aaaa(packet, n, "other.test", 0x1234, &a) == AETHER_DNS_MISMATCH);
    for (size_t i = 0; i < n; ++i)
        assert(aether_dns_parse_aaaa(packet, i, "example.test", 0x1234, &a) != AETHER_DNS_OK);
    packet[q] = 0xc0; packet[q + 1] = (uint8_t)q;
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    memcpy(packet, query, q); put16(packet + 2, 0x8380);
    assert(aether_dns_parse_aaaa(packet, q, "example.test", 0x1234, &a) == AETHER_DNS_TRUNCATED);
    put16(packet + 2, 0x8183);
    assert(aether_dns_parse_aaaa(packet, q, "example.test", 0x1234, &a) == AETHER_DNS_NXDOMAIN);
    put16(packet + 2, 0x8180);
    assert(aether_dns_parse_aaaa(packet, q, "example.test", 0x1234, &a) == AETHER_DNS_NO_DATA);
    /* A CNAME pointing back to the question must terminate at the alias limit. */
    const uint8_t self[] = {0xc0, 12};
    put16(packet + 6, 1);
    n = record(q, 12, 5, 10, self, sizeof(self));
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_ALIAS_LIMIT);
    memcpy(packet, query, q);
    put16(packet + 2, 0x8180); put16(packet + 6, 1); put16(packet + 10, 1);
    n = record(q, 12, 28, 60, address, sizeof(address));
    n = record(n, 12, 65280, 60, padding, AETHER_DNS_MAX_TCP_MESSAGE - n - 12);
    assert(n == AETHER_DNS_MAX_TCP_MESSAGE);
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_OK);
    assert(a.count == 1 && a.ttl == 60);
    assert(aether_dns_parse_aaaa(packet, n + 1, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    puts("DNS query, compressed answers, bounds and alias tests passed");
    return 0;
}
