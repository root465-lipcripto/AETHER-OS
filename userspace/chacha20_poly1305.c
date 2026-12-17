#include "chacha20_poly1305.h"
#include "sha256.h"

static uint32_t load32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void store32(uint8_t *p, uint32_t x) {
    for (unsigned i=0; i<4; ++i) p[i]=(uint8_t)(x>>(8*i));
}
static uint32_t rotl(uint32_t x, unsigned n) { return (x<<n)|(x>>(32u-n)); }
static void quarter(uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
    *a+=*b; *d=rotl(*d^*a,16);
    *c+=*d; *b=rotl(*b^*c,12);
    *a+=*b; *d=rotl(*d^*a,8);
    *c+=*d; *b=rotl(*b^*c,7);
}
static void block(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter,
                  uint8_t out[64]) {
    uint32_t initial[16]={0x61707865,0x3320646e,0x79622d32,0x6b206574};
    uint32_t x[16];
    for (unsigned i=0; i<8; ++i) initial[4+i]=load32(key+4*i);
    initial[12]=counter;
    for (unsigned i=0; i<3; ++i) initial[13+i]=load32(nonce+4*i);
    for (unsigned i=0; i<16; ++i) x[i]=initial[i];
    for (unsigned i=0; i<10; ++i) {
        quarter(&x[0],&x[4],&x[8],&x[12]); quarter(&x[1],&x[5],&x[9],&x[13]);
        quarter(&x[2],&x[6],&x[10],&x[14]); quarter(&x[3],&x[7],&x[11],&x[15]);
        quarter(&x[0],&x[5],&x[10],&x[15]); quarter(&x[1],&x[6],&x[11],&x[12]);
        quarter(&x[2],&x[7],&x[8],&x[13]); quarter(&x[3],&x[4],&x[9],&x[14]);
    }
    for (unsigned i=0; i<16; ++i) store32(out+4*i,x[i]+initial[i]);
    aether_crypto_clear(x,sizeof(x)); aether_crypto_clear(initial,sizeof(initial));
}
static void stream_xor(const uint8_t key[32], const uint8_t nonce[12],
                       const uint8_t *in, uint8_t *out, size_t length) {
    uint8_t bytes[64]; uint32_t counter=1;
    while (length) {
        block(key,nonce,counter++,bytes);
        size_t count=length<64 ? length : 64;
        for (size_t i=0; i<count; ++i) out[i]=in[i]^bytes[i];
        in+=count; out+=count; length-=count;
    }
    aether_crypto_clear(bytes,sizeof(bytes));
}

/* Five 26-bit limbs. The high bit of a complete block represents 2^128. */
struct poly {
    uint32_t r[5], h[5], pad[4];
    uint8_t pending[16];
    size_t used;
};
#define MASK26 UINT32_C(0x3ffffff)
static void poly_init(struct poly *p, const uint8_t key[32]) {
    uint32_t t0=load32(key), t1=load32(key+4), t2=load32(key+8), t3=load32(key+12);
    p->r[0]=t0&0x3ffffff;
    p->r[1]=((t0>>26)|(t1<<6))&0x3ffff03;
    p->r[2]=((t1>>20)|(t2<<12))&0x3ffc0ff;
    p->r[3]=((t2>>14)|(t3<<18))&0x3f03fff;
    p->r[4]=(t3>>8)&0x00fffff;
    for (unsigned i=0; i<5; ++i) p->h[i]=0;
    for (unsigned i=0; i<4; ++i) p->pad[i]=load32(key+16+4*i);
    p->used=0;
}
static void poly_block(struct poly *p, const uint8_t bytes[16], uint32_t high) {
    uint32_t t0=load32(bytes), t1=load32(bytes+4), t2=load32(bytes+8), t3=load32(bytes+12);
    uint32_t h0=p->h[0]+(t0&MASK26);
    uint32_t h1=p->h[1]+(((t0>>26)|(t1<<6))&MASK26);
    uint32_t h2=p->h[2]+(((t1>>20)|(t2<<12))&MASK26);
    uint32_t h3=p->h[3]+(((t2>>14)|(t3<<18))&MASK26);
    uint32_t h4=p->h[4]+(t3>>8)+high;
    uint32_t r0=p->r[0], r1=p->r[1], r2=p->r[2], r3=p->r[3], r4=p->r[4];
    uint64_t d0=(uint64_t)h0*r0+(uint64_t)h1*(r4*5u)+(uint64_t)h2*(r3*5u)+
                (uint64_t)h3*(r2*5u)+(uint64_t)h4*(r1*5u);
    uint64_t d1=(uint64_t)h0*r1+(uint64_t)h1*r0+(uint64_t)h2*(r4*5u)+
                (uint64_t)h3*(r3*5u)+(uint64_t)h4*(r2*5u);
    uint64_t d2=(uint64_t)h0*r2+(uint64_t)h1*r1+(uint64_t)h2*r0+
                (uint64_t)h3*(r4*5u)+(uint64_t)h4*(r3*5u);
    uint64_t d3=(uint64_t)h0*r3+(uint64_t)h1*r2+(uint64_t)h2*r1+
                (uint64_t)h3*r0+(uint64_t)h4*(r4*5u);
    uint64_t d4=(uint64_t)h0*r4+(uint64_t)h1*r3+(uint64_t)h2*r2+
                (uint64_t)h3*r1+(uint64_t)h4*r0;
    p->h[0]=(uint32_t)d0&MASK26; d1+=d0>>26;
    p->h[1]=(uint32_t)d1&MASK26; d2+=d1>>26;
    p->h[2]=(uint32_t)d2&MASK26; d3+=d2>>26;
    p->h[3]=(uint32_t)d3&MASK26; d4+=d3>>26;
    p->h[4]=(uint32_t)d4&MASK26;
    uint64_t low=(uint64_t)p->h[0]+(d4>>26)*5u;
    p->h[0]=(uint32_t)low&MASK26;
    p->h[1]+=(uint32_t)(low>>26);
}
static void poly_update(struct poly *p, const uint8_t *data, size_t length) {
    while (length) {
        size_t count=16-p->used;
        if (count>length) count=length;
        for (size_t i=0; i<count; ++i) p->pending[p->used+i]=data[i];
        p->used+=count; data+=count; length-=count;
        if (p->used==16) { poly_block(p,p->pending,1u<<24); p->used=0; }
    }
}
static void poly_final(struct poly *p, uint8_t tag[16]) {
    if (p->used) {
        p->pending[p->used++]=1;
        while (p->used<16) p->pending[p->used++]=0;
        poly_block(p,p->pending,0);
    }
    uint32_t h0=p->h[0], h1=p->h[1], h2=p->h[2], h3=p->h[3], h4=p->h[4];
    h2+=h1>>26; h1&=MASK26; h3+=h2>>26; h2&=MASK26;
    h4+=h3>>26; h3&=MASK26; h0+=(h4>>26)*5u; h4&=MASK26;
    h1+=h0>>26; h0&=MASK26;
    uint32_t g0=h0+5u, g1=h1+(g0>>26), g2=h2+(g1>>26);
    uint32_t g3=h3+(g2>>26), g4=h4+(g3>>26)-(1u<<26);
    g0&=MASK26; g1&=MASK26; g2&=MASK26; g3&=MASK26;
    uint32_t mask=(g4>>31)-1u;
    g4&=MASK26;
    h0=(h0&~mask)|(g0&mask); h1=(h1&~mask)|(g1&mask);
    h2=(h2&~mask)|(g2&mask); h3=(h3&~mask)|(g3&mask); h4=(h4&~mask)|(g4&mask);
    uint32_t words[4]={h0|(h1<<26),(h1>>6)|(h2<<20),(h2>>12)|(h3<<14),(h3>>18)|(h4<<8)};
    uint64_t carry=0;
    for (unsigned i=0; i<4; ++i) {
        carry+=(uint64_t)words[i]+p->pad[i];
        store32(tag+4*i,(uint32_t)carry); carry>>=32;
    }
    aether_crypto_clear(words,sizeof(words)); aether_crypto_clear(p,sizeof(*p));
}
static void pad16(struct poly *p, size_t n) {
    static const uint8_t zero[16]={0};
    if (n%16) poly_update(p,zero,16-n%16);
}
static void authenticate(const uint8_t key[32], const uint8_t nonce[12],
                         const void *aad, size_t aad_length, const void *cipher,
                         size_t length, uint8_t tag[16]) {
    uint8_t first[64], sizes[16];
    block(key,nonce,0,first);
    struct poly p; poly_init(&p,first);
    aether_crypto_clear(first,sizeof(first));
    poly_update(&p,aad,aad_length); pad16(&p,aad_length);
    poly_update(&p,cipher,length); pad16(&p,length);
    for (unsigned i=0; i<8; ++i) {
        sizes[i]=(uint8_t)((uint64_t)aad_length>>(8*i));
        sizes[8+i]=(uint8_t)((uint64_t)length>>(8*i));
    }
    poly_update(&p,sizes,16); poly_final(&p,tag);
}
static bool valid(const uint8_t *key, const uint8_t *nonce, const void *aad, size_t aad_length,
                  const void *in, size_t length, const void *out, const uint8_t *tag) {
    return key && nonce && tag && (aad || !aad_length) && (in || !length) &&
           (out || !length) && (uint64_t)length <= (uint64_t)UINT32_MAX*64u;
}
bool aether_chacha20_poly1305_seal(const uint8_t key[32], const uint8_t nonce[12],
    const void *aad, size_t aad_length, const void *plain, size_t length,
    void *cipher, uint8_t tag[16]) {
    if (!valid(key,nonce,aad,aad_length,plain,length,cipher,tag)) return false;
    stream_xor(key,nonce,plain,cipher,length);
    authenticate(key,nonce,aad,aad_length,cipher,length,tag);
    return true;
}
bool aether_chacha20_poly1305_open(const uint8_t key[32], const uint8_t nonce[12],
    const void *aad, size_t aad_length, const void *cipher, size_t length,
    const uint8_t tag[16], void *plain) {
    if (!valid(key,nonce,aad,aad_length,cipher,length,plain,tag)) return false;
    uint8_t expected[16];
    authenticate(key,nonce,aad,aad_length,cipher,length,expected);
    bool ok=aether_crypto_equal(expected,tag,16);
    aether_crypto_clear(expected,sizeof(expected));
    if (ok) stream_xor(key,nonce,cipher,plain,length);
    return ok;
}
