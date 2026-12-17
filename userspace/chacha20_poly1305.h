#ifndef AETHER_CHACHA20_POLY1305_H
#define AETHER_CHACHA20_POLY1305_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* RFC 8439 AEAD. Input and output may be identical. Other overlaps are
   unsupported. A nonce must never be reused with the same key. */
bool aether_chacha20_poly1305_seal(const uint8_t key[32], const uint8_t nonce[12],
    const void *aad, size_t aad_length, const void *plain, size_t length,
    void *cipher, uint8_t tag[16]);
/* Authentication is checked before any plaintext is written. */
bool aether_chacha20_poly1305_open(const uint8_t key[32], const uint8_t nonce[12],
    const void *aad, size_t aad_length, const void *cipher, size_t length,
    const uint8_t tag[16], void *plain);
#endif
