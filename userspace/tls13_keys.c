#include "tls13_keys.h"

bool aether_tls13_expand_label(const uint8_t secret[32], const char *label,
    const void *context, size_t context_length, void *out, size_t length) {
    if (!secret || !label || (!context && context_length) || (!out && length) ||
        context_length>255 || length>255u*32u) return false;
    size_t label_length=0;
    while (label_length<=249 && label[label_length]) ++label_length;
    if (!label_length || label_length>249) return false;
    uint8_t info[2+1+255+1+255];
    size_t n=0;
    info[n++]=(uint8_t)(length>>8); info[n++]=(uint8_t)length;
    info[n++]=(uint8_t)(6+label_length);
    static const char prefix[]="tls13 ";
    for (unsigned i=0; i<6; ++i) info[n++]=(uint8_t)prefix[i];
    for (size_t i=0; i<label_length; ++i) info[n++]=(uint8_t)label[i];
    info[n++]=(uint8_t)context_length;
    for (size_t i=0; i<context_length; ++i) info[n++]=((const uint8_t *)context)[i];
    bool ok=aether_hkdf_sha256_expand(secret,info,n,out,length);
    aether_crypto_clear(info,sizeof(info));
    return ok;
}
bool aether_tls13_handshake(const uint8_t shared_secret[32], const uint8_t transcript_hash[32],
                            struct aether_tls13_handshake_keys *out) {
    if (!shared_secret || !transcript_hash || !out) return false;
    /* TLS requires aborting when X25519 produces an all-zero shared secret. */
    uint8_t nonzero=0;
    for (unsigned i=0; i<32; ++i) nonzero|=shared_secret[i];
    if (!nonzero) return false;
    uint8_t zero[32]={0}, empty_hash[32], early[32], derived[32], handshake[32];
    struct aether_tls13_handshake_keys result;
    bool ok=aether_sha256_hash(NULL,0,empty_hash) &&
        aether_hkdf_sha256_extract(NULL,0,zero,32,early) &&
        aether_tls13_expand_label(early,"derived",empty_hash,32,derived,32) &&
        aether_hkdf_sha256_extract(derived,32,shared_secret,32,handshake) &&
        aether_tls13_expand_label(handshake,"c hs traffic",transcript_hash,32,result.client,32) &&
        aether_tls13_expand_label(handshake,"s hs traffic",transcript_hash,32,result.server,32) &&
        aether_tls13_expand_label(handshake,"derived",empty_hash,32,derived,32) &&
        aether_hkdf_sha256_extract(derived,32,zero,32,result.main_secret);
    if (ok) *out=result;
    aether_crypto_clear(&result,sizeof(result));
    aether_crypto_clear(early,sizeof(early)); aether_crypto_clear(derived,sizeof(derived));
    aether_crypto_clear(handshake,sizeof(handshake)); aether_crypto_clear(empty_hash,sizeof(empty_hash));
    return ok;
}
bool aether_tls13_application(const uint8_t main_secret[32], const uint8_t transcript_hash[32],
                              struct aether_tls13_application_keys *out) {
    if (!main_secret || !transcript_hash || !out) return false;
    struct aether_tls13_application_keys result;
    bool ok=aether_tls13_expand_label(main_secret,"c ap traffic",transcript_hash,32,result.client,32) &&
        aether_tls13_expand_label(main_secret,"s ap traffic",transcript_hash,32,result.server,32) &&
        aether_tls13_expand_label(main_secret,"exp master",transcript_hash,32,result.exporter,32);
    if (ok) *out=result;
    aether_crypto_clear(&result,sizeof(result));
    return ok;
}
bool aether_tls13_finished(const uint8_t traffic_secret[32], const uint8_t transcript_hash[32],
                           uint8_t verify_data[32]) {
    if (!traffic_secret || !transcript_hash || !verify_data) return false;
    uint8_t key[32];
    bool ok=aether_tls13_expand_label(traffic_secret,"finished",NULL,0,key,32) &&
        aether_hmac_sha256(key,32,transcript_hash,32,verify_data);
    aether_crypto_clear(key,sizeof(key)); return ok;
}
bool aether_tls13_verify_finished(const uint8_t traffic_secret[32], const uint8_t transcript_hash[32],
                                  const uint8_t verify_data[32]) {
    uint8_t expected[32];
    bool ok=verify_data && aether_tls13_finished(traffic_secret,transcript_hash,expected) &&
        aether_crypto_equal(expected,verify_data,32);
    aether_crypto_clear(expected,sizeof(expected)); return ok;
}
bool aether_tls13_traffic_update(const uint8_t secret[32], uint8_t next[32]) {
    if (!secret || !next) return false;
    uint8_t temporary[32];
    bool ok=aether_tls13_expand_label(secret,"traffic upd",NULL,0,temporary,32);
    if (ok) for (unsigned i=0; i<32; ++i) next[i]=temporary[i];
    aether_crypto_clear(temporary,sizeof(temporary)); return ok;
}
bool aether_tls13_traffic_key(const uint8_t secret[32], void *key, size_t key_length,
                              void *iv, size_t iv_length) {
    if (!secret || !key || !iv || !key_length || !iv_length ||
        key_length>255u*32u || iv_length>255u*32u) return false;
    return aether_tls13_expand_label(secret,"key",NULL,0,key,key_length) &&
        aether_tls13_expand_label(secret,"iv",NULL,0,iv,iv_length);
}
