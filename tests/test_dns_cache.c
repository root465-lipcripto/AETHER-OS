#include "dns_cache.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct aether_dns_cache cache;
    struct aether_dns_answers input = {.count = 1, .ttl = 3}, output = {0};
    uint8_t server[16] = {0x20, 1}, other[16] = {0x20, 2};
    input.addresses[0][15] = 42;
    aether_dns_cache_init(&cache);
    assert(!aether_dns_cache_lookup(&cache, server, "example.test", 100, &output));
    assert(aether_dns_cache_store(&cache, server, "Example.TEST.", 100, &input));
    assert(aether_dns_cache_lookup(&cache, server, "example.test", 100, &output));
    assert(output.count == 1 && output.ttl == 3 && output.addresses[0][15] == 42);
    assert(!aether_dns_cache_lookup(&cache, other, "example.test", 100, &output));
    assert(aether_dns_cache_lookup(&cache, server, "example.test", 201, &output) && output.ttl == 1);
    assert(aether_dns_cache_lookup(&cache, server, "example.test", 399, &output) && output.ttl == 0);
    assert(!aether_dns_cache_lookup(&cache, server, "example.test", 400, &output));
    input.ttl = 0;
    assert(!aether_dns_cache_store(&cache, server, "example.test", 400, &input));
    input.ttl = 3; input.count = AETHER_DNS_MAX_ADDRESSES + 1;
    assert(!aether_dns_cache_store(&cache, server, "example.test", 400, &input));
    input.count = 1;
    assert(!aether_dns_cache_store(&cache, server, "a..b", 400, &input));
    assert(aether_dns_cache_store(&cache, server, "wrap.test", UINT64_MAX - 49, &input));
    assert(aether_dns_cache_lookup(&cache, server, "wrap.test", 50, &output) && output.ttl == 2);
    aether_dns_cache_init(&cache);
    char name[] = "n0.test";
    for (unsigned i = 0; i < AETHER_DNS_CACHE_CAPACITY; ++i) {
        name[1] = (char)('0' + i);
        assert(aether_dns_cache_store(&cache, server, name, 0, &input));
    }
    assert(aether_dns_cache_store(&cache, server, "new.test", 0, &input));
    assert(!aether_dns_cache_lookup(&cache, server, "n0.test", 0, &output));
    assert(aether_dns_cache_lookup(&cache, server, "new.test", 0, &output));
    input.ttl = 9;
    assert(aether_dns_cache_store(&cache, server, "NEW.TEST.", 10, &input));
    assert(aether_dns_cache_lookup(&cache, server, "new.test", 10, &output) && output.ttl == 9);
    aether_dns_cache_init(&cache);
    assert(!aether_dns_cache_lookup(&cache, server, "new.test", 10, &output));
    puts("DNS cache TTL, isolation, replacement and clock wrap tests passed");
    return 0;
}
