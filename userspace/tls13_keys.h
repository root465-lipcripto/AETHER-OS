#ifndef AETHER_TLS13_KEYS_H
#define AETHER_TLS13_KEYS_H
#include "sha256.h"

/* TLS 1.3 SHA-256 key derivation. This module does not authenticate peers,
   negotiate cipher suites, implement a record layer or perform key exchange. */
struct aether_tls13_handshake_keys {
    uint8_t client[32], server[32], main_secret[32];
};
struct aether_tls13_application_keys {
    uint8_t client[32], server[32], exporter[32];
};
/* Labels exclude the "tls13 " prefix. Context is the raw context, not
   automatically hashed. Output must not overlap the secret or context. */
bool aether_tls13_expand_label(const uint8_t secret[32], const char *label,
    const void *context, size_t context_length, void *out, size_t length);
/* Full, non-PSK handshake. transcript_hash covers ClientHello through
   ServerHello, including handshake headers and excluding record headers. */
bool aether_tls13_handshake(const uint8_t shared_secret[32], const uint8_t transcript_hash[32],
                            struct aether_tls13_handshake_keys *out);
/* transcript_hash covers ClientHello through server Finished. */
bool aether_tls13_application(const uint8_t main_secret[32], const uint8_t transcript_hash[32],
                              struct aether_tls13_application_keys *out);
bool aether_tls13_finished(const uint8_t traffic_secret[32], const uint8_t transcript_hash[32],
                           uint8_t verify_data[32]);
bool aether_tls13_verify_finished(const uint8_t traffic_secret[32], const uint8_t transcript_hash[32],
                                  const uint8_t verify_data[32]);
bool aether_tls13_traffic_update(const uint8_t secret[32], uint8_t next[32]);
/* Key and IV lengths depend on the negotiated AEAD. */
bool aether_tls13_traffic_key(const uint8_t secret[32], void *key, size_t key_length,
                              void *iv, size_t iv_length);
#endif
