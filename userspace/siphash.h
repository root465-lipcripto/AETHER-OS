#ifndef AETHER_SIPHASH_H
#define AETHER_SIPHASH_H
#include <stddef.h>
#include <stdint.h>
/* SipHash-2-4, with a 128-bit key and a 64-bit result. */
uint64_t aether_siphash24(const uint8_t key[16], const uint8_t *data, size_t length);
#endif
