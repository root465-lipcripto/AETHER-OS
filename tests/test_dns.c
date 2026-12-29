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
    assert(q == 41 && query[12] == 7 && !memcmp(query + 13, "example", 7));
    assert(!aether_dns_query_aaaa("Example.TEST.", 0x1234, query, q - 1));
    assert(query[10] == 0 && query[11] == 1 && query[q - 11] == 0 &&
           query[q - 10] == 0 && query[q - 9] == 41 && query[q - 8] == 4 &&
           query[q - 7] == 0xd0 && query[q - 6] == 0 && query[q - 5] == 0 &&
           query[q - 4] == 0 && query[q - 3] == 0 && query[q - 2] == 0 && query[q - 1] == 0);
    assert(!aether_dns_query_aaaa("a..b", 1, query, sizeof(query)));
    assert(!aether_dns_query_aaaa("example", 1, query, 16));
    char long_label[65]; memset(long_label, 'a', 64); long_label[64] = 0;
    assert(!aether_dns_query_aaaa(long_label, 1, query, sizeof(query)));
    size_t question = q - 11;
    memcpy(packet, query, question);
    put16(packet + 10, 0);
    put16(packet + 2, 0x8180); put16(packet + 6, 2);
    const uint8_t alias[] = {5, 'a', 'l', 'i', 'a', 's', 0xc0, 20};
    size_t alias_offset = question + 12;
    size_t n = record(question, 12, 5, 60, alias, sizeof(alias));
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
    memcpy(packet, query, question); put16(packet + 10, 0); put16(packet + 2, 0x8380);
    assert(aether_dns_parse_aaaa(packet, question, "example.test", 0x1234, &a) == AETHER_DNS_TRUNCATED);
    put16(packet + 2, 0x8183);
    assert(aether_dns_parse_aaaa(packet, question, "example.test", 0x1234, &a) == AETHER_DNS_NXDOMAIN);
    put16(packet + 2, 0x8180);
    assert(aether_dns_parse_aaaa(packet, question, "example.test", 0x1234, &a) == AETHER_DNS_NO_DATA);
    /* A CNAME pointing back to the question must terminate at the alias limit. */
    const uint8_t self[] = {0xc0, 12};
    put16(packet + 6, 1);
    n = record(question, 12, 5, 10, self, sizeof(self));
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_ALIAS_LIMIT);
    /* A valid response OPT record is accepted and its option TLVs are bounded. */
    memcpy(packet, query, question);
    put16(packet + 2, 0x8180); put16(packet + 6, 1); put16(packet + 10, 1);
    n = record(question, 12, 28, 60, address, sizeof(address));
    packet[n] = 0;
    put16(packet + n + 1, 41); put16(packet + n + 3, 1232);
    packet[n + 5] = packet[n + 6] = packet[n + 7] = packet[n + 8] = 0;
    put16(packet + n + 9, 5);
    put16(packet + n + 11, 65001); put16(packet + n + 13, 1); packet[n + 15] = 0xaa;
    n += 16;
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_OK);
    packet[n - 6] = 2; /* Option length exceeds RDLENGTH. */
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    packet[n - 6] = 5;
    packet[n - 10] = 1; /* Unsupported EDNS version. */
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    packet[n - 10] = 0;
    packet[n - 11] = 0x10; /* Extended RCODE is a server error. */
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_SERVER_ERROR);
    packet[n - 11] = 0;
    put16(packet + 10, 2);
    memcpy(packet + n, packet + n - 16, 16);
    assert(aether_dns_parse_aaaa(packet, n + 16, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    put16(packet + 6, 2); put16(packet + 10, 0);
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    memcpy(packet, query, question);
    put16(packet + 2, 0x8180); put16(packet + 6, 1); put16(packet + 10, 1);
    n = record(question, 12, 28, 60, address, sizeof(address));
    n = record(n, 12, 65280, 60, padding, AETHER_DNS_MAX_TCP_MESSAGE - n - 12);
    assert(n == AETHER_DNS_MAX_TCP_MESSAGE);
    assert(aether_dns_parse_aaaa(packet, n, "example.test", 0x1234, &a) == AETHER_DNS_OK);
    assert(a.count == 1 && a.ttl == 60);
    assert(aether_dns_parse_aaaa(packet, n + 1, "example.test", 0x1234, &a) == AETHER_DNS_INVALID);
    puts("DNS query, compressed answers, bounds and alias tests passed");
    return 0;
}
