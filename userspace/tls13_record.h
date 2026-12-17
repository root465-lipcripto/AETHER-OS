#ifndef AETHER_TLS13_RECORD_H
#define AETHER_TLS13_RECORD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_TLS13_CONTENT_MAX 16384u
#define AETHER_TLS13_RECORD_MAX (5u + AETHER_TLS13_CONTENT_MAX + 1u + 16u)
#define AETHER_TLS13_ALERT 21u
#define AETHER_TLS13_HANDSHAKE 22u
#define AETHER_TLS13_APPLICATION 23u

/* One direction per context. Never initialize two senders with the same
   traffic secret. Replace the context only after the protocol changes keys. */
struct aether_tls13_record {
    uint8_t key[32], iv[12];
    uint64_t sequence;
    bool active;
};
bool aether_tls13_record_init(struct aether_tls13_record *ctx, const uint8_t traffic_secret[32]);
void aether_tls13_record_clear(struct aether_tls13_record *ctx);
/* Produces a complete TLSCiphertext with optional zero padding. The input
   and output buffers must not overlap. Failure leaves the sequence unchanged. */
bool aether_tls13_record_seal(struct aether_tls13_record *ctx, uint8_t type,
    const void *content, size_t length, size_t padding, void *record,
    size_t capacity, size_t *record_length);
/* Takes exactly one complete record. On success, plaintext starts at
   record + 5 and content_length excludes type and padding. A malformed or
   unauthenticated record disables the context. */
bool aether_tls13_record_open(struct aether_tls13_record *ctx, uint8_t *record,
    size_t record_length, uint8_t *type, size_t *content_length);
#endif
