#include "sha256.h"

static const uint32_t constants[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

void aether_crypto_clear(void *data, size_t length) {
    volatile uint8_t *p = data;
    while (length--) *p++ = 0;
}
bool aether_crypto_equal(const void *a, const void *b, size_t length) {
    if ((!a || !b) && length) return false;
    const uint8_t *x = a, *y = b;
    uint8_t difference = 0;
    for (size_t i = 0; i < length; ++i) difference |= x[i] ^ y[i];
    return difference == 0;
}
static uint32_t rotate(uint32_t x, unsigned n) { return (x >> n) | (x << (32u-n)); }
static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void compress(struct aether_sha256 *ctx, const uint8_t block[64]) {
    uint32_t w[64];
    for (unsigned i=0; i<16; ++i) w[i]=read32(block+4*i);
    for (unsigned i=16; i<64; ++i) {
        uint32_t x=w[i-15], y=w[i-2];
        w[i]=(rotate(x,7)^rotate(x,18)^(x>>3))+w[i-16]+
             (rotate(y,17)^rotate(y,19)^(y>>10))+w[i-7];
    }
    uint32_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2], d=ctx->state[3];
    uint32_t e=ctx->state[4], f=ctx->state[5], g=ctx->state[6], h=ctx->state[7];
    for (unsigned i=0; i<64; ++i) {
        uint32_t t1=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+constants[i]+w[i];
        uint32_t t2=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
    ctx->state[4]+=e; ctx->state[5]+=f; ctx->state[6]+=g; ctx->state[7]+=h;
    aether_crypto_clear(w,sizeof(w));
}
void aether_sha256_init(struct aether_sha256 *ctx) {
    static const uint32_t initial[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    for (unsigned i=0; i<8; ++i) ctx->state[i]=initial[i];
    ctx->bytes=0; ctx->used=0;
}
bool aether_sha256_update(struct aether_sha256 *ctx, const void *data, size_t length) {
    if (!ctx || (!data && length) || ctx->bytes > UINT64_MAX/8u ||
        length > UINT64_MAX/8u-ctx->bytes) return false;
    const uint8_t *p=data;
    ctx->bytes+=length;
    while (length) {
        size_t take=64u-ctx->used;
        if (take>length) take=length;
        for (size_t i=0; i<take; ++i) ctx->block[ctx->used+i]=p[i];
        ctx->used+=take; p+=take; length-=take;
        if (ctx->used==64) { compress(ctx,ctx->block); ctx->used=0; }
    }
    return true;
}
void aether_sha256_final(struct aether_sha256 *ctx, uint8_t out[32]) {
    uint64_t bits=ctx->bytes*8u;
    ctx->block[ctx->used++]=0x80;
    if (ctx->used>56) {
        while (ctx->used<64) ctx->block[ctx->used++]=0;
        compress(ctx,ctx->block); ctx->used=0;
    }
    while (ctx->used<56) ctx->block[ctx->used++]=0;
    for (unsigned i=0; i<8; ++i) ctx->block[56+i]=(uint8_t)(bits>>(56u-8u*i));
    compress(ctx,ctx->block);
    for (unsigned i=0; i<8; ++i) for (unsigned j=0; j<4; ++j)
        out[4*i+j]=(uint8_t)(ctx->state[i]>>(24u-8u*j));
    aether_crypto_clear(ctx,sizeof(*ctx));
}
bool aether_sha256_hash(const void *data, size_t length, uint8_t out[32]) {
    if (!out) return false;
    struct aether_sha256 ctx;
    aether_sha256_init(&ctx);
    if (!aether_sha256_update(&ctx,data,length)) { aether_crypto_clear(&ctx,sizeof(ctx)); return false; }
    aether_sha256_final(&ctx,out);
    return true;
}
struct hmac { struct aether_sha256 inner, outer; };
static bool hmac_init(struct hmac *ctx, const void *key, size_t length) {
    if ((!key && length) || length>UINT64_MAX/8u) return false;
    uint8_t pad[64]={0}, digest[32];
    if (length>64) {
        if (!aether_sha256_hash(key,length,digest)) return false;
        key=digest; length=32;
    }
    for (size_t i=0; i<length; ++i) pad[i]=((const uint8_t *)key)[i];
    aether_sha256_init(&ctx->inner); aether_sha256_init(&ctx->outer);
    for (unsigned i=0; i<64; ++i) pad[i]^=0x36;
    (void)aether_sha256_update(&ctx->inner,pad,64);
    for (unsigned i=0; i<64; ++i) pad[i]^=0x36^0x5c;
    (void)aether_sha256_update(&ctx->outer,pad,64);
    aether_crypto_clear(pad,sizeof(pad)); aether_crypto_clear(digest,sizeof(digest));
    return true;
}
static void hmac_final(struct hmac *ctx, uint8_t out[32]) {
    uint8_t digest[32];
    aether_sha256_final(&ctx->inner,digest);
    (void)aether_sha256_update(&ctx->outer,digest,32);
    aether_sha256_final(&ctx->outer,out);
    aether_crypto_clear(digest,sizeof(digest)); aether_crypto_clear(ctx,sizeof(*ctx));
}
bool aether_hmac_sha256(const void *key, size_t key_length, const void *data,
                        size_t length, uint8_t out[32]) {
    struct hmac ctx;
    if (!out || (!data && length) || !hmac_init(&ctx,key,key_length)) return false;
    if (!aether_sha256_update(&ctx.inner,data,length)) { aether_crypto_clear(&ctx,sizeof(ctx)); return false; }
    hmac_final(&ctx,out); return true;
}
bool aether_hkdf_sha256_extract(const void *salt, size_t salt_length,
                                const void *ikm, size_t ikm_length, uint8_t out[32]) {
    /* An empty HMAC key is equivalent to the RFC 5869 zero salt. */
    return aether_hmac_sha256(salt,salt_length,ikm,ikm_length,out);
}
bool aether_hkdf_sha256_expand(const uint8_t prk[32], const void *info, size_t info_length,
                               void *out, size_t length) {
    if (!prk || (!info && info_length) || (!out && length) || length>255u*32u ||
        info_length>UINT64_MAX/8u-97u) return false;
    uint8_t previous[32]={0}, *dest=out;
    size_t done=0, previous_length=0;
    for (unsigned counter=1; done<length; ++counter) {
        struct hmac ctx;
        uint8_t byte=(uint8_t)counter;
        (void)hmac_init(&ctx,prk,32);
        (void)aether_sha256_update(&ctx.inner,previous,previous_length);
        (void)aether_sha256_update(&ctx.inner,info,info_length);
        (void)aether_sha256_update(&ctx.inner,&byte,1);
        hmac_final(&ctx,previous); previous_length=32;
        size_t take=length-done;
        if (take>32) take=32;
        for (size_t i=0; i<take; ++i) dest[done+i]=previous[i];
        done+=take;
    }
    aether_crypto_clear(previous,sizeof(previous));
    return true;
}
