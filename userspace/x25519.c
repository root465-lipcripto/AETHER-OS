#include "x25519.h"
#include "sha256.h"

/* Field elements modulo 2^255 - 19, represented in five 51-bit limbs.
   All loop bounds and branches in the ladder are independent of the scalar. */
typedef struct { uint64_t v[5]; } fe;
#define MASK51 ((UINT64_C(1)<<51)-1)
static void carry(fe *a) {
    for (unsigned round=0; round<3; ++round) {
        for (unsigned i=0; i<4; ++i) {
            a->v[i+1]+=a->v[i]>>51; a->v[i]&=MASK51;
        }
        uint64_t high=a->v[4]>>51; a->v[4]&=MASK51;
        a->v[0]+=19u*high;
    }
}
static fe add(fe a, fe b) {
    fe r;
    for (unsigned i=0; i<5; ++i) r.v[i]=a.v[i]+b.v[i];
    carry(&r); return r;
}
static fe sub(fe a, fe b) {
    fe r;
    r.v[0]=a.v[0]+2u*(MASK51-18u)-b.v[0];
    for (unsigned i=1; i<5; ++i) r.v[i]=a.v[i]+2u*MASK51-b.v[i];
    carry(&r); return r;
}
static fe multiply(fe a, fe b) {
    __uint128_t t[5]={0};
    for (unsigned i=0; i<5; ++i) for (unsigned j=0; j<5; ++j) {
        unsigned k=i+j;
        if (k<5) t[k]+=(__uint128_t)a.v[i]*b.v[j];
        else t[k-5]+=(__uint128_t)a.v[i]*b.v[j]*19u;
    }
    for (unsigned i=0; i<4; ++i) { t[i+1]+=t[i]>>51; t[i]&=MASK51; }
    __uint128_t high=t[4]>>51; t[4]&=MASK51;
    t[0]+=high*19u;
    fe r;
    for (unsigned i=0; i<5; ++i) r.v[i]=(uint64_t)t[i];
    carry(&r);
    aether_crypto_clear(t,sizeof(t)); return r;
}
static void swap(fe *a, fe *b, uint64_t bit) {
    uint64_t mask=0u-bit;
    for (unsigned i=0; i<5; ++i) {
        uint64_t x=mask&(a->v[i]^b->v[i]); a->v[i]^=x; b->v[i]^=x;
    }
}
static fe decode(const uint8_t bytes[32]) {
    fe r={{0}};
    for (unsigned bit=0; bit<255; ++bit)
        r.v[bit/51]|=(uint64_t)((bytes[bit/8]>>(bit%8))&1u)<<(bit%51);
    return r;
}
static void encode(fe a, uint8_t bytes[32]) {
    carry(&a);
    /* If a >= p, a + 19 crosses 2^255. Select its low 255 bits. */
    fe reduced=a;
    reduced.v[0]+=19u;
    for (unsigned i=0; i<4; ++i) {
        reduced.v[i+1]+=reduced.v[i]>>51; reduced.v[i]&=MASK51;
    }
    uint64_t overflow=reduced.v[4]>>51; reduced.v[4]&=MASK51;
    uint64_t mask=0u-overflow;
    for (unsigned i=0; i<5; ++i) a.v[i]=(a.v[i]&~mask)|(reduced.v[i]&mask);
    for (unsigned i=0; i<32; ++i) bytes[i]=0;
    for (unsigned bit=0; bit<255; ++bit)
        bytes[bit/8]|=(uint8_t)(((a.v[bit/51]>>(bit%51))&1u)<<(bit%8));
    aether_crypto_clear(&a,sizeof(a)); aether_crypto_clear(&reduced,sizeof(reduced));
}
static fe inverse(fe a) {
    /* Fermat inversion using the fixed exponent p - 2 = 2^255 - 21. */
    fe r={{1,0,0,0,0}};
    for (int bit=254; bit>=0; --bit) {
        r=multiply(r,r);
        if (bit>=5 || bit==3 || bit==1 || bit==0) r=multiply(r,a);
    }
    return r;
}
bool aether_x25519(uint8_t out[32], const uint8_t private_key[32], const uint8_t public_key[32]) {
    if (!out || !private_key || !public_key) return false;
    uint8_t scalar[32];
    for (unsigned i=0; i<32; ++i) scalar[i]=private_key[i];
    scalar[0]&=248u; scalar[31]&=127u; scalar[31]|=64u;
    fe x1=decode(public_key), x2={{1,0,0,0,0}}, z2={{0}}, x3=x1, z3={{1,0,0,0,0}};
    const fe a24={{121665,0,0,0,0}};
    uint64_t previous=0;
    for (int bit=254; bit>=0; --bit) {
        uint64_t current=(scalar[bit/8]>>(bit%8))&1u;
        swap(&x2,&x3,previous^current); swap(&z2,&z3,previous^current); previous=current;
        fe a=add(x2,z2), aa=multiply(a,a), b=sub(x2,z2), bb=multiply(b,b);
        fe e=sub(aa,bb), c=add(x3,z3), d=sub(x3,z3);
        fe da=multiply(d,a), cb=multiply(c,b);
        fe sum=add(da,cb), difference=sub(da,cb);
        x3=multiply(sum,sum); z3=multiply(x1,multiply(difference,difference));
        x2=multiply(aa,bb); z2=multiply(e,add(aa,multiply(a24,e)));
    }
    swap(&x2,&x3,previous); swap(&z2,&z3,previous);
    fe result=multiply(x2,inverse(z2));
    encode(result,out);
    uint8_t nonzero=0;
    for (unsigned i=0; i<32; ++i) nonzero|=out[i];
    aether_crypto_clear(scalar,sizeof(scalar));
    aether_crypto_clear(&x1,sizeof(x1)); aether_crypto_clear(&x2,sizeof(x2));
    aether_crypto_clear(&z2,sizeof(z2)); aether_crypto_clear(&x3,sizeof(x3));
    aether_crypto_clear(&z3,sizeof(z3)); aether_crypto_clear(&result,sizeof(result));
    return nonzero!=0;
}
bool aether_x25519_public(uint8_t out[32], const uint8_t private_key[32]) {
    static const uint8_t base[32]={9};
    return aether_x25519(out,private_key,base);
}
