#include "crypto_vectors.h"
#include <stdio.h>
int main(void) {
    int line=crypto_vectors();
    if (line) { fprintf(stderr,"Crypto vector failed at line %d\n",line); return 1; }
    puts("SHA-256, HMAC, HKDF, ChaCha20-Poly1305 and TLS 1.3 record vectors passed");
    return 0;
}
