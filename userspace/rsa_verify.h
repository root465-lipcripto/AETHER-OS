#ifndef AETHER_RSA_VERIFY_H
#define AETHER_RSA_VERIFY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_RSA_MAX_BYTES 512u
/* Big-endian modulus. Only full-width 2048, 3072 and 4096 bit keys with
   public exponent 65537 are supported. This API performs public operations only. */
struct aether_rsa_public {
    size_t length;
    uint8_t modulus[AETHER_RSA_MAX_BYTES];
};
bool aether_rsa_public_set(struct aether_rsa_public *key, const uint8_t *modulus,
                           size_t length, uint32_t exponent);
bool aether_rsa_verify_pkcs1_sha256(const struct aether_rsa_public *key,
    const uint8_t hash[32], const uint8_t *signature, size_t length);
bool aether_rsa_verify_pss_sha256(const struct aether_rsa_public *key,
    const uint8_t hash[32], const uint8_t *signature, size_t length);
#endif
