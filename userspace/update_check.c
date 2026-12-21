#include "include/aether.h"
#include "update_manifest.h"

/* The build script supplies only a public modulus and a verification floor. */
#ifndef AETHER_UPDATE_KEY_BYTES
#error "Build with scripts/build-update-check.py and a provisioned public key"
#endif
static const uint8_t modulus[] = AETHER_UPDATE_KEY_BYTES;
static uint8_t chunk[4096];
static struct aether_update_verifier verifier;
static struct aether_rsa_public key;
#define STAGE_CHUNK 65536u
#define STAGE_CHUNKS 6u
#define STAGE_LIMIT (STAGE_CHUNK * STAGE_CHUNKS)
#if defined(AETHER_UPDATE_STAGE) || defined(AETHER_UPDATE_CANDIDATE)
static const char candidate_name[] = "candidate.pkg";
static const char *const chunk_names[STAGE_CHUNKS] = {
    "candidate.0", "candidate.1", "candidate.2",
    "candidate.3", "candidate.4", "candidate.5"
};
static int64_t named_read(const char *name, size_t name_length, uint64_t offset,
                          void *buffer, size_t length) {
    return aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, name_length,
                          offset, (uintptr_t)buffer, length, 0);
}
#endif
#ifdef AETHER_UPDATE_CANDIDATE
static uint64_t candidate_size;
static bool candidate_chunked;
static bool candidate_open(void) {
    uint8_t descriptor[48], hash[32];
    if (named_read(candidate_name, 13, 0, descriptor, sizeof(descriptor)) != (int64_t)sizeof(descriptor))
        return false;
    if (aether_crypto_equal(descriptor, "AETHUPD1", 8)) return true;
    if (!aether_crypto_equal(descriptor, "AETHSTG1", 8) ||
        named_read(candidate_name, 13, sizeof(descriptor), chunk, 1) != 0) return false;
    for (unsigned i = 0; i < 8; ++i) candidate_size |= (uint64_t)descriptor[8 + i] << (8u * i);
    if (candidate_size <= STAGE_CHUNK || candidate_size > STAGE_LIMIT) return false;
    struct aether_sha256 digest;
    aether_sha256_init(&digest);
    for (uint64_t offset = 0, index = 0; offset < candidate_size; ++index) {
        size_t size = candidate_size - offset < STAGE_CHUNK ?
                      (size_t)(candidate_size - offset) : STAGE_CHUNK;
        for (size_t at = 0; at < size;) {
            size_t count = size - at < sizeof(chunk) ? size - at : sizeof(chunk);
            if (named_read(chunk_names[index], 11, at, chunk, count) != (int64_t)count ||
                !aether_sha256_update(&digest, chunk, count)) return false;
            at += count;
        }
        if (named_read(chunk_names[index], 11, size, chunk, 1) != 0) return false;
        offset += size;
    }
    aether_sha256_final(&digest, hash);
    if (!aether_crypto_equal(hash, descriptor + 16, sizeof(hash))) return false;
    candidate_chunked = true;
    return true;
}
static int64_t read_at(uint64_t offset, void *buffer, size_t length) {
    if (!candidate_chunked) return named_read(candidate_name, 13, offset, buffer, length);
    if (offset >= candidate_size) return 0;
    if (length > candidate_size - offset) length = (size_t)(candidate_size - offset);
    size_t done = 0;
    while (done < length) {
        size_t index = (size_t)(offset / STAGE_CHUNK), at = (size_t)(offset % STAGE_CHUNK);
        size_t count = STAGE_CHUNK - at;
        if (count > length - done) count = length - done;
        if (named_read(chunk_names[index], 11, at, (uint8_t *)buffer + done, count) != (int64_t)count)
            return -1;
        offset += count;
        done += count;
    }
    return (int64_t)done;
}
#else
static const char package_name[] = "update.pkg";
static int64_t read_at(uint64_t offset, void *buffer, size_t length) {
    return aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)package_name,
        sizeof(package_name) - 1u, offset, (uintptr_t)buffer, length, 0);
}
#endif
static int64_t fail(const char *message, size_t length) {
    aether_write(message, length);
    return 1;
}
#define FAIL(message) return fail(message, sizeof(message) - 1u)

#ifdef AETHER_UPDATE_STAGE
/* Each AFS replacement is bounded and journaled. Publish the descriptor
   only after every chunk has been written and read back. */
static bool write_checked(const char *name, size_t name_length,
                          const uint8_t *data, size_t length) {
    int64_t written = aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)name,
        name_length, (uintptr_t)data, length, 0, 0);
    if (written != (int64_t)length) return false;
    for (size_t offset = 0; offset < length;) {
        size_t count = length - offset;
        if (count > sizeof(chunk)) count = sizeof(chunk);
        if (named_read(name, name_length, offset, chunk, count) != (int64_t)count ||
            !aether_crypto_equal(chunk, data + offset, count)) return false;
        offset += count;
    }
    return named_read(name, name_length, length, chunk, 1) == 0;
}
int64_t aether_main(void) {
    if (!aether_rsa_public_set(&key, modulus, sizeof(modulus), 65537))
        FAIL("AETHER UPDATE KEY INVALID\n");
    uint8_t *staged = aether_memory_map((STAGE_LIMIT + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
    if (!staged) FAIL("AETHER UPDATE STAGING MEMORY FAILED\n");
    size_t length = 0;
    while (length < STAGE_LIMIT) {
        size_t count = STAGE_LIMIT - length;
        if (count > STAGE_CHUNK) count = STAGE_CHUNK;
        int64_t got = read_at(length, staged + length, count);
        if (got < 0 || (uint64_t)got > count)
            FAIL("AETHER UPDATE STAGING READ FAILED\n");
        length += (size_t)got;
        if ((size_t)got < count) break;
    }
    if (length < AETHER_UPDATE_HEADER_SIZE + AETHER_UPDATE_SIGNATURE_SIZE ||
        read_at(length, chunk, 1) != 0)
        FAIL("AETHER UPDATE STAGING LENGTH REJECTED\n");
    enum aether_update_result result = aether_update_begin(&verifier, staged,
        staged + AETHER_UPDATE_HEADER_SIZE, &key, AETHER_UPDATE_INSTALLED_SEQUENCE);
    if (result == AETHER_UPDATE_ROLLBACK) FAIL("AETHER UPDATE ROLLBACK REJECTED\n");
    if (result == AETHER_UPDATE_SIGNATURE) FAIL("AETHER UPDATE SIGNATURE REJECTED\n");
    if (result != AETHER_UPDATE_OK) FAIL("AETHER UPDATE FORMAT REJECTED\n");
    size_t prefix = AETHER_UPDATE_HEADER_SIZE + AETHER_UPDATE_SIGNATURE_SIZE;
    if (length != prefix + verifier.manifest.payload_size ||
        aether_update_feed(&verifier, staged + prefix, length - prefix) != AETHER_UPDATE_OK)
        FAIL("AETHER UPDATE STAGING LENGTH REJECTED\n");
    if (aether_update_finish(&verifier) != AETHER_UPDATE_OK)
        FAIL("AETHER UPDATE DIGEST REJECTED\n");
    if (length <= STAGE_CHUNK) {
        if (!write_checked(candidate_name, sizeof(candidate_name) - 1u, staged, length))
            FAIL("AETHER UPDATE STAGING WRITE FAILED\n");
    } else {
        static const uint8_t invalid[] = {'A','E','T','H','B','A','D','1'};
        uint8_t descriptor[48] = {'A','E','T','H','S','T','G','1'};
        if (!write_checked(candidate_name, sizeof(candidate_name) - 1u, invalid, sizeof(invalid)))
            FAIL("AETHER UPDATE STAGING WRITE FAILED\n");
        for (size_t offset = 0, index = 0; offset < length; ++index) {
            size_t count = length - offset;
            if (count > STAGE_CHUNK) count = STAGE_CHUNK;
            if (index >= STAGE_CHUNKS ||
                !write_checked(chunk_names[index], 11, staged + offset, count))
                FAIL("AETHER UPDATE STAGING WRITE FAILED\n");
            offset += count;
        }
        for (unsigned i = 0; i < 8; ++i) descriptor[8 + i] = (uint8_t)((uint64_t)length >> (8u * i));
        if (!aether_sha256_hash(staged, length, descriptor + 16) ||
            !write_checked(candidate_name, sizeof(candidate_name) - 1u, descriptor, sizeof(descriptor)))
            FAIL("AETHER UPDATE STAGING WRITE FAILED\n");
    }
    (void)aether_memory_unmap(staged);
    aether_write("AETHER UPDATE STAGED\n", sizeof("AETHER UPDATE STAGED\n") - 1u);
    return 0;
}
#else
static uint8_t header[AETHER_UPDATE_HEADER_SIZE], signature[AETHER_UPDATE_SIGNATURE_SIZE];
int64_t aether_main(void) {
    if (!aether_rsa_public_set(&key, modulus, sizeof(modulus), 65537))
        FAIL("AETHER UPDATE KEY INVALID\n");
#ifdef AETHER_UPDATE_CANDIDATE
    if (!candidate_open()) FAIL("AETHER UPDATE CANDIDATE REJECTED\n");
#endif
    if (read_at(0, header, sizeof(header)) != (int64_t)sizeof(header) ||
        read_at(sizeof(header), signature, sizeof(signature)) != (int64_t)sizeof(signature))
        FAIL("AETHER UPDATE READ FAILED\n");
    enum aether_update_result result = aether_update_begin(&verifier, header, signature,
        &key, AETHER_UPDATE_INSTALLED_SEQUENCE);
    if (result == AETHER_UPDATE_ROLLBACK) FAIL("AETHER UPDATE ROLLBACK REJECTED\n");
    if (result == AETHER_UPDATE_SIGNATURE) FAIL("AETHER UPDATE SIGNATURE REJECTED\n");
    if (result != AETHER_UPDATE_OK) FAIL("AETHER UPDATE FORMAT REJECTED\n");
    uint64_t offset = sizeof(header) + sizeof(signature), remaining = verifier.manifest.payload_size;
    while (remaining) {
        size_t count = remaining < sizeof(chunk) ? (size_t)remaining : sizeof(chunk);
        if (read_at(offset, chunk, count) != (int64_t)count)
            FAIL("AETHER UPDATE LENGTH REJECTED\n");
        if (aether_update_feed(&verifier, chunk, count) != AETHER_UPDATE_OK)
            FAIL("AETHER UPDATE LENGTH REJECTED\n");
        offset += count;
        remaining -= count;
    }
    if (read_at(offset, chunk, 1) != 0) FAIL("AETHER UPDATE LENGTH REJECTED\n");
    if (aether_update_finish(&verifier) != AETHER_UPDATE_OK)
        FAIL("AETHER UPDATE DIGEST REJECTED\n");
    aether_write("AETHER UPDATE VERIFIED\n", sizeof("AETHER UPDATE VERIFIED\n") - 1u);
    return 0;
}

#endif
