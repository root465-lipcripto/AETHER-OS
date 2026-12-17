#ifndef AETHER_X509_VERIFY_H
#define AETHER_X509_VERIFY_H
#include "rsa_verify.h"

#define AETHER_X509_MAX_CERT 32768u
#define AETHER_X509_MAX_CHAIN 8u
#define AETHER_X509_STORE_MAX (512u * 1024u)
#define AETHER_X509_ANCHORS_MAX 128u
/* The caller owns the immutable DER trust anchor and supplies a trusted UTC
   time as YYYYMMDDHHMMSS. Keep the anchor alive for the context lifetime. */
struct aether_x509_auth {
    const uint8_t *root;
    size_t root_length;
    uint64_t utc;
    bool verified;
    struct aether_rsa_public leaf;
};
bool aether_x509_auth_init(struct aether_x509_auth *auth, const uint8_t *root,
                            size_t root_length, uint64_t utc);
/* Compatible with aether_tls13_auth callbacks. Entries are TLS CertificateEntry
   vectors, without the outer list length. Only an ordered chain is accepted. */
bool aether_x509_chain(void *auth, const char *hostname, const uint8_t *entries, size_t length);
bool aether_x509_signature(void *auth, uint16_t scheme, const uint8_t *data, size_t length,
                            const uint8_t *signature, size_t signature_length);
void aether_x509_auth_clear(struct aether_x509_auth *auth);
/* ATB1 contains an explicitly provisioned set of DER trust anchors. The caller
   owns the immutable bundle and must refresh UTC when starting a connection. */
struct aether_x509_store {
    const uint8_t *bundle;
    size_t length;
    uint64_t utc;
    struct aether_x509_auth selected;
};
bool aether_x509_anchor_supported(const uint8_t *der, size_t length);
bool aether_x509_store_init(struct aether_x509_store *store, const uint8_t *bundle,
                             size_t length, uint64_t utc);
bool aether_x509_store_chain(void *store, const char *hostname, const uint8_t *entries, size_t length);
bool aether_x509_store_signature(void *store, uint16_t scheme, const uint8_t *data, size_t length,
                                  const uint8_t *signature, size_t signature_length);
void aether_x509_store_clear(struct aether_x509_store *store);
#endif
