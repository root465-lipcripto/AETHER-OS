#include "siphash.h"

static uint64_t load64(const uint8_t *p) {
    uint64_t v = 0;
    for (unsigned i = 0; i < 8; ++i) v |= (uint64_t)p[i] << (8 * i);
    return v;
}
static uint64_t rotate(uint64_t x, unsigned n) { return (x << n) | (x >> (64 - n)); }
static void round24(uint64_t *a, uint64_t *b, uint64_t *c, uint64_t *d) {
    *a += *b; *b = rotate(*b, 13); *b ^= *a; *a = rotate(*a, 32);
    *c += *d; *d = rotate(*d, 16); *d ^= *c;
    *a += *d; *d = rotate(*d, 21); *d ^= *a;
    *c += *b; *b = rotate(*b, 17); *b ^= *c; *c = rotate(*c, 32);
}
uint64_t aether_siphash24(const uint8_t key[16], const uint8_t *data, size_t length) {
    uint64_t k0 = load64(key), k1 = load64(key + 8);
    uint64_t a = UINT64_C(0x736f6d6570736575) ^ k0, b = UINT64_C(0x646f72616e646f6d) ^ k1;
    uint64_t c = UINT64_C(0x6c7967656e657261) ^ k0, d = UINT64_C(0x7465646279746573) ^ k1;
    size_t offset = 0;
    while (length - offset >= 8) {
        uint64_t m = load64(data + offset);
        d ^= m; round24(&a, &b, &c, &d); round24(&a, &b, &c, &d); a ^= m;
        offset += 8;
    }
    uint64_t last = (uint64_t)(length & 0xffu) << 56;
    for (unsigned i = 0; offset + i < length; ++i) last |= (uint64_t)data[offset + i] << (8 * i);
    d ^= last; round24(&a, &b, &c, &d); round24(&a, &b, &c, &d); a ^= last;
    c ^= 0xff;
    for (unsigned i = 0; i < 4; ++i) round24(&a, &b, &c, &d);
    return a ^ b ^ c ^ d;
}
