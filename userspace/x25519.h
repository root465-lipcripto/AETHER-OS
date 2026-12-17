#ifndef AETHER_X25519_H
#define AETHER_X25519_H
#include <stdbool.h>
#include <stdint.h>

/* RFC 7748 X25519. The shared-secret API rejects an all-zero result.
   Callers must generate private keys with a cryptographic random source. */
bool aether_x25519(uint8_t out[32], const uint8_t private_key[32], const uint8_t public_key[32]);
bool aether_x25519_public(uint8_t out[32], const uint8_t private_key[32]);
#endif
