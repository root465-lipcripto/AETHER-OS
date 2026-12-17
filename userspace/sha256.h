#ifndef AETHER_SHA256_H
#define AETHER_SHA256_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_SHA256_SIZE 32u
#define AETHER_SHA256_BLOCK 64u
struct aether_sha256 {
    uint32_t state[8];
    uint64_t bytes;
    size_t used;
    uint8_t block[AETHER_SHA256_BLOCK];
};
/* Final consumes and clears the context. Update rejects lengths that cannot
   be represented by the SHA-256 64-bit bit count. */
void aether_sha256_init(struct aether_sha256 *ctx);
bool aether_sha256_update(struct aether_sha256 *ctx, const void *data, size_t length);
void aether_sha256_final(struct aether_sha256 *ctx, uint8_t out[32]);
bool aether_sha256_hash(const void *data, size_t length, uint8_t out[32]);
bool aether_hmac_sha256(const void *key, size_t key_length, const void *data,
                        size_t length, uint8_t out[32]);
bool aether_hkdf_sha256_extract(const void *salt, size_t salt_length,
                                const void *ikm, size_t ikm_length, uint8_t out[32]);
/* Output must not overlap PRK or info. Maximum output is 255 * 32 bytes. */
bool aether_hkdf_sha256_expand(const uint8_t prk[32], const void *info, size_t info_length,
                               void *out, size_t length);
void aether_crypto_clear(void *data, size_t length);
bool aether_crypto_equal(const void *a, const void *b, size_t length);
#endif
