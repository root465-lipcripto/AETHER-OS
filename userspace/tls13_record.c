#include "tls13_record.h"
#include "tls13_keys.h"
#include "chacha20_poly1305.h"

static bool content_type(uint8_t type) {
    return type==AETHER_TLS13_ALERT || type==AETHER_TLS13_HANDSHAKE ||
           type==AETHER_TLS13_APPLICATION;
}
static void nonce_for(const struct aether_tls13_record *ctx, uint8_t nonce[12]) {
    for (unsigned i=0; i<12; ++i) nonce[i]=ctx->iv[i];
    for (unsigned i=0; i<8; ++i) nonce[11-i]^=(uint8_t)(ctx->sequence>>(8*i));
}
static void advance(struct aether_tls13_record *ctx) {
    if (ctx->sequence==UINT64_MAX) aether_tls13_record_clear(ctx);
    else ++ctx->sequence;
}
void aether_tls13_record_clear(struct aether_tls13_record *ctx) {
    if (ctx) aether_crypto_clear(ctx,sizeof(*ctx));
}
bool aether_tls13_record_init(struct aether_tls13_record *ctx, const uint8_t traffic_secret[32]) {
    if (!ctx || !traffic_secret) return false;
    struct aether_tls13_record next={0};
    bool ok=aether_tls13_traffic_key(traffic_secret,next.key,32,next.iv,12);
    aether_tls13_record_clear(ctx);
    if (ok) { next.active=true; *ctx=next; }
    aether_tls13_record_clear(&next);
    return ok;
}
bool aether_tls13_record_seal(struct aether_tls13_record *ctx, uint8_t type,
    const void *content, size_t length, size_t padding, void *record,
    size_t capacity, size_t *record_length) {
    if (!ctx || !ctx->active || !content_type(type) || (!content && length) ||
        !record || !record_length || length>AETHER_TLS13_CONTENT_MAX ||
        padding>AETHER_TLS13_CONTENT_MAX-length ||
        (!length && type!=AETHER_TLS13_APPLICATION)) return false;
    size_t inner=length+1u+padding, total=5u+inner+16u;
    if (capacity<total) return false;
    uint8_t *r=record, nonce[12];
    r[0]=23; r[1]=3; r[2]=3; r[3]=(uint8_t)((inner+16u)>>8); r[4]=(uint8_t)(inner+16u);
    for (size_t i=0; i<length; ++i) r[5+i]=((const uint8_t *)content)[i];
    r[5+length]=type;
    for (size_t i=0; i<padding; ++i) r[6+length+i]=0;
    nonce_for(ctx,nonce);
    bool ok=aether_chacha20_poly1305_seal(ctx->key,nonce,r,5,r+5,inner,r+5,r+5+inner);
    aether_crypto_clear(nonce,sizeof(nonce));
    if (!ok) return false;
    *record_length=total; advance(ctx); return true;
}
bool aether_tls13_record_open(struct aether_tls13_record *ctx, uint8_t *r,
    size_t length, uint8_t *type, size_t *content_length) {
    if (!ctx || !ctx->active) return false;
    if (!r || !type || !content_length || length<22u || length>AETHER_TLS13_RECORD_MAX ||
        r[0]!=23 || r[1]!=3 || r[2]!=3 || ((size_t)r[3]<<8|r[4])!=length-5u) goto fail;
    size_t inner=length-21u;
    uint8_t nonce[12]; nonce_for(ctx,nonce);
    bool ok=aether_chacha20_poly1305_open(ctx->key,nonce,r,5,r+5,inner,r+5+inner,r+5);
    aether_crypto_clear(nonce,sizeof(nonce));
    if (!ok) goto fail;
    size_t end=inner;
    while (end && !r[5+end-1]) --end;
    if (!end || !content_type(r[5+end-1]) ||
        (end==1 && r[5]!=AETHER_TLS13_APPLICATION)) goto fail;
    *type=r[5+end-1]; *content_length=end-1u;
    advance(ctx); return true;
fail:
    aether_tls13_record_clear(ctx); return false;
}
