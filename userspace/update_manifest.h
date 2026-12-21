#ifndef AETHER_UPDATE_MANIFEST_H
#define AETHER_UPDATE_MANIFEST_H

#include "rsa_verify.h"
#include "sha256.h"

#define AETHER_UPDATE_HEADER_SIZE 96u
#define AETHER_UPDATE_SIGNATURE_SIZE 256u
#define AETHER_UPDATE_MAX_PAYLOAD (16u * 1024u * 1024u)
#define AETHER_UPDATE_TARGET_SIZE 24u
#define AETHER_UPDATE_KERNEL 1u
#define AETHER_UPDATE_AEX 2u

enum aether_update_result {
    AETHER_UPDATE_OK = 0,
    AETHER_UPDATE_FORMAT,
    AETHER_UPDATE_SIGNATURE,
    AETHER_UPDATE_ROLLBACK,
    AETHER_UPDATE_LENGTH,
    AETHER_UPDATE_DIGEST
};

struct aether_update_manifest {
    uint64_t sequence, payload_size;
    uint32_t kind;
    char target[AETHER_UPDATE_TARGET_SIZE];
    uint8_t digest[32];
};

struct aether_update_verifier {
    struct aether_update_manifest manifest;
    struct aether_sha256 hash;
    uint64_t received;
    bool active;
};

/* A trusted, independently provisioned key is required. No payload is accepted
   before the signature and rollback floor have been checked. */
enum aether_update_result aether_update_begin(struct aether_update_verifier *v,
    const uint8_t header[AETHER_UPDATE_HEADER_SIZE],
    const uint8_t signature[AETHER_UPDATE_SIGNATURE_SIZE],
    const struct aether_rsa_public *key, uint64_t installed_sequence);
enum aether_update_result aether_update_feed(struct aether_update_verifier *v,
    const void *data, size_t length);
enum aether_update_result aether_update_finish(struct aether_update_verifier *v);
#endif
