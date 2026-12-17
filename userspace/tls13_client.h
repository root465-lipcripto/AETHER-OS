#ifndef AETHER_TLS13_CLIENT_H
#define AETHER_TLS13_CLIENT_H
#include "tls13_record.h"
#include "sha256.h"

#define AETHER_TLS13_HANDSHAKE_MAX 32768u
#define AETHER_TLS13_HOST_MAX 253u
enum aether_tls13_client_state {
    AETHER_TLS13_NEW, AETHER_TLS13_SERVER_HELLO, AETHER_TLS13_EXTENSIONS,
    AETHER_TLS13_CERTIFICATE, AETHER_TLS13_CERT_VERIFY, AETHER_TLS13_SERVER_FINISHED,
    AETHER_TLS13_SEND_FINISHED, AETHER_TLS13_CONNECTED, AETHER_TLS13_FAILED
};
/* Both callbacks are mandatory. The first must validate the entire chain,
   hostname, validity period and trust anchor. The second verifies the
   CertificateVerify signature with the validated leaf key. */
struct aether_tls13_auth {
    void *user;
    bool (*chain)(void *user, const char *hostname, const uint8_t *entries, size_t length);
    bool (*signature)(void *user, uint16_t scheme, const uint8_t *signed_data,
                      size_t signed_length, const uint8_t *signature, size_t signature_length);
};
struct aether_tls13_client {
    enum aether_tls13_client_state state;
    struct aether_tls13_auth auth;
    struct aether_sha256 transcript;
    struct aether_tls13_record tx, rx;
    uint8_t private_key[32], session_id[32], main_secret[32];
    uint8_t client_handshake[32], server_handshake[32], client_application[32], server_application[32];
    char hostname[AETHER_TLS13_HOST_MAX+1u];
    uint8_t message[AETHER_TLS13_HANDSHAKE_MAX+4u];
    size_t used, expected;
    bool update_pending, peer_closed, sent_close;
};
/* entropy contains 96 fresh cryptographically random bytes for the random,
   legacy session ID and X25519 private key. Never reuse it. */
bool aether_tls13_client_start(struct aether_tls13_client *client, const char *hostname,
    const uint8_t entropy[96], struct aether_tls13_auth auth,
    uint8_t *record, size_t capacity, size_t *length);
/* Feed exactly one complete TLS record. The buffer is mutable and may be
   decrypted in place. Any protocol or authentication failure destroys keys. */
bool aether_tls13_client_feed(struct aether_tls13_client *client, uint8_t *record, size_t length);
/* Call after the server Finished has been verified. */
bool aether_tls13_client_finish(struct aether_tls13_client *client,
    uint8_t *record, size_t capacity, size_t *length);
bool aether_tls13_client_write(struct aether_tls13_client *client, const void *data,
    size_t length, uint8_t *record, size_t capacity, size_t *record_length);
/* Returns application bytes at record + 5. Post-handshake tickets and key
   updates return zero bytes. A close_notify sets peer_closed. */
bool aether_tls13_client_read(struct aether_tls13_client *client, uint8_t *record,
    size_t length, size_t *content_length);
/* Send a requested KeyUpdate before the next application record. */
bool aether_tls13_client_control(struct aether_tls13_client *client,
    uint8_t *record, size_t capacity, size_t *length);
bool aether_tls13_client_close(struct aether_tls13_client *client,
    uint8_t *record, size_t capacity, size_t *length);
void aether_tls13_client_clear(struct aether_tls13_client *client);
#endif
