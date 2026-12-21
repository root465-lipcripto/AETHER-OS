#include "update_manifest.h"

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t le64(const uint8_t *p) {
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}
static bool target_char(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

enum aether_update_result aether_update_begin(struct aether_update_verifier *v,
    const uint8_t header[AETHER_UPDATE_HEADER_SIZE],
    const uint8_t signature[AETHER_UPDATE_SIGNATURE_SIZE],
    const struct aether_rsa_public *key, uint64_t installed_sequence) {
    if (!v) return AETHER_UPDATE_FORMAT;
    v->active = false;
    v->received = 0;
    if (!header || !signature || !key || key->length != AETHER_UPDATE_SIGNATURE_SIZE)
        return AETHER_UPDATE_FORMAT;
    static const uint8_t magic[8] = {'A','E','T','H','U','P','D','1'};
    if (!aether_crypto_equal(header, magic, sizeof(magic)) ||
        le32(header + 8) != 1 || le32(header + 12) != 1 || le32(header + 36) != 0)
        return AETHER_UPDATE_FORMAT;
    uint64_t sequence = le64(header + 16), size = le64(header + 24);
    uint32_t kind = le32(header + 32);
    if (!sequence || !size || size > AETHER_UPDATE_MAX_PAYLOAD ||
        (kind != AETHER_UPDATE_KERNEL && kind != AETHER_UPDATE_AEX))
        return AETHER_UPDATE_FORMAT;
    size_t n = 0;
    while (n < AETHER_UPDATE_TARGET_SIZE && header[40 + n]) {
        if (!target_char(header[40 + n])) return AETHER_UPDATE_FORMAT;
        ++n;
    }
    if (!n || n == AETHER_UPDATE_TARGET_SIZE) return AETHER_UPDATE_FORMAT;
    for (size_t i = n; i < AETHER_UPDATE_TARGET_SIZE; ++i)
        if (header[40 + i]) return AETHER_UPDATE_FORMAT;
    if (kind == AETHER_UPDATE_KERNEL &&
        (n != 6 || !aether_crypto_equal(header + 40, "kernel", 6)))
        return AETHER_UPDATE_FORMAT;
    uint8_t hash[32];
    if (!aether_sha256_hash(header, AETHER_UPDATE_HEADER_SIZE, hash) ||
        !aether_rsa_verify_pss_sha256(key, hash, signature, AETHER_UPDATE_SIGNATURE_SIZE))
        return AETHER_UPDATE_SIGNATURE;
    if (sequence <= installed_sequence) return AETHER_UPDATE_ROLLBACK;
    v->manifest.sequence = sequence;
    v->manifest.payload_size = size;
    v->manifest.kind = kind;
    for (size_t i = 0; i < AETHER_UPDATE_TARGET_SIZE; ++i)
        v->manifest.target[i] = (char)header[40 + i];
    for (size_t i = 0; i < 32; ++i) v->manifest.digest[i] = header[64 + i];
    aether_sha256_init(&v->hash);
    v->active = true;
    return AETHER_UPDATE_OK;
}

enum aether_update_result aether_update_feed(struct aether_update_verifier *v,
    const void *data, size_t length) {
    if (!v || !v->active) return AETHER_UPDATE_LENGTH;
    if ((!data && length) || length > v->manifest.payload_size - v->received ||
        !aether_sha256_update(&v->hash, data, length)) {
        v->active = false;
        return AETHER_UPDATE_LENGTH;
    }
    v->received += length;
    return AETHER_UPDATE_OK;
}

enum aether_update_result aether_update_finish(struct aether_update_verifier *v) {
    if (!v || !v->active) return AETHER_UPDATE_LENGTH;
    v->active = false;
    if (v->received != v->manifest.payload_size) return AETHER_UPDATE_LENGTH;
    uint8_t hash[32];
    aether_sha256_final(&v->hash, hash);
    return aether_crypto_equal(hash, v->manifest.digest, sizeof(hash)) ?
           AETHER_UPDATE_OK : AETHER_UPDATE_DIGEST;
}
