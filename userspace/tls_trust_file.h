#ifndef AETHER_TLS_TRUST_FILE_H
#define AETHER_TLS_TRUST_FILE_H
#include "x509_verify.h"

#define AETHER_TLS_ROOTS_FILE "tls-roots.atb"
enum aether_tls_trust_result {
    AETHER_TLS_TRUST_OK, AETHER_TLS_TRUST_NO_CLOCK, AETHER_TLS_TRUST_NO_FILE,
    AETHER_TLS_TRUST_IO, AETHER_TLS_TRUST_INVALID, AETHER_TLS_TRUST_NO_MEMORY
};
struct aether_tls_trust_file {
    uint8_t *data;
    size_t length;
    struct aether_x509_store store;
};
/* Load the operator-provisioned AFS bundle and current UTC. The resulting
   store owns its mapping until close. Initialize the object to zero first. */
enum aether_tls_trust_result aether_tls_trust_open(struct aether_tls_trust_file *trust);
void aether_tls_trust_close(struct aether_tls_trust_file *trust);
#endif
