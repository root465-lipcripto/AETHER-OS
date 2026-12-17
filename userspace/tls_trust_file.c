#include "tls_trust_file.h"
#include "include/aether.h"

void aether_tls_trust_close(struct aether_tls_trust_file *trust) {
    if (!trust) return;
    aether_x509_store_clear(&trust->store);
    if (trust->data) (void)aether_memory_unmap(trust->data);
    trust->data=0; trust->length=0;
}
enum aether_tls_trust_result aether_tls_trust_open(struct aether_tls_trust_file *trust) {
    if (!trust) return AETHER_TLS_TRUST_INVALID;
    aether_tls_trust_close(trust);
    uint64_t utc=(uint64_t)aether_call0(AETHER_SYS_CLOCK_UTC);
    if (!utc) return AETHER_TLS_TRUST_NO_CLOCK;
    trust->data=aether_memory_map(AETHER_X509_STORE_MAX/AETHER_PAGE_SIZE);
    if (!trust->data) return AETHER_TLS_TRUST_NO_MEMORY;
    static const char name[]=AETHER_TLS_ROOTS_FILE;
    while (trust->length<AETHER_X509_STORE_MAX) {
        size_t count=AETHER_X509_STORE_MAX-trust->length;
        if (count>65536u) count=65536u;
        int64_t n=aether_syscall6(AETHER_SYS_AFS_READ,(uintptr_t)name,sizeof(name)-1u,
            trust->length,(uintptr_t)(trust->data+trust->length),count,0);
        if (n<0 || (uint64_t)n>count) {
            aether_tls_trust_close(trust);
            return n==-(int64_t)AETHER_ENOENT ? AETHER_TLS_TRUST_NO_FILE : AETHER_TLS_TRUST_IO;
        }
        if (!n) break;
        trust->length+=(size_t)n;
    }
    if (trust->length==AETHER_X509_STORE_MAX) {
        uint8_t extra;
        int64_t n=aether_syscall6(AETHER_SYS_AFS_READ,(uintptr_t)name,sizeof(name)-1u,
            trust->length,(uintptr_t)&extra,1,0);
        if (n!=0) {
            aether_tls_trust_close(trust);
            return n<0 ? AETHER_TLS_TRUST_IO : AETHER_TLS_TRUST_INVALID;
        }
    }
    if (!aether_x509_store_init(&trust->store,trust->data,trust->length,utc)) {
        aether_tls_trust_close(trust);
        return AETHER_TLS_TRUST_INVALID;
    }
    return AETHER_TLS_TRUST_OK;
}
