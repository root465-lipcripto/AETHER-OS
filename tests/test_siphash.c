#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "siphash.h"

int main(void) {
    uint8_t key[16], message[64];
    const struct { unsigned length; uint64_t hash; } vectors[] = {
        {0, UINT64_C(0x726fdb47dd0e0e31)},
        {1, UINT64_C(0x74f839c593dc67fd)},
        {2, UINT64_C(0x0d6c8009d9a94f5a)},
        {3, UINT64_C(0x85676696d7fb7e2d)},
        {4, UINT64_C(0xcf2794e0277187b7)},
        {7, UINT64_C(0xab0200f58b01d137)},
        {8, UINT64_C(0x93f5f5799a932462)},
        {15, UINT64_C(0xa129ca6149be45e5)},
        {63, UINT64_C(0x958a324ceb064572)}
    };
    for (unsigned i = 0; i < sizeof(key); ++i) key[i] = (uint8_t)i;
    for (unsigned i = 0; i < sizeof(message); ++i) message[i] = (uint8_t)i;
    for (unsigned i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i)
        assert(aether_siphash24(key, message, vectors[i].length) == vectors[i].hash);
    puts("SipHash-2-4 reference vectors passed");
    return 0;
}
