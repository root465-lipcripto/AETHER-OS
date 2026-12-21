#include "rsa_verify.h"
#include "sha256.h"

#define LIMBS (AETHER_RSA_MAX_BYTES / 4u)

static bool valid_size(size_t n) { return n == 256u || n == 384u || n == 512u; }

bool aether_rsa_public_set(struct aether_rsa_public *key, const uint8_t *modulus,
                           size_t length, uint32_t exponent) {
    if (!key) return false;
    key->length = 0;
    if (!modulus || !valid_size(length) || exponent != 65537u ||
        !(modulus[0] & 0x80u) || !(modulus[length-1] & 1u)) return false;
    for (size_t i=0; i<length; ++i) key->modulus[i]=modulus[i];
    key->length=length;
    return true;
}

static int compare(const uint32_t *a, const uint32_t *b, size_t count) {
    for (size_t i=count; i; --i) {
        if (a[i-1] != b[i-1]) return a[i-1] > b[i-1] ? 1 : -1;
    }
    return 0;
}
/* Inputs are reduced modulo n. The carry is part of the comparison, and
   subtraction modulo 2^(32*count) handles the carry case as well. */
static void add_mod(uint32_t *a, const uint32_t *b, const uint32_t *n, size_t count) {
    uint64_t carry=0;
    for (size_t i=0; i<count; ++i) {
        uint64_t sum=(uint64_t)a[i]+b[i]+carry;
        a[i]=(uint32_t)sum; carry=sum>>32;
    }
    if (carry || compare(a,n,count)>=0) {
        uint64_t borrow=0;
        for (size_t i=0; i<count; ++i) {
            uint64_t sub=(uint64_t)n[i]+borrow;
            uint64_t value=a[i];
            a[i]=(uint32_t)(value-sub); borrow=value<sub;
        }
    }
}
/* Straightforward bounded modular multiplication. All operands are public. */
static void multiply_mod(uint32_t *out, const uint32_t *a, const uint32_t *b,
                         const uint32_t *n, size_t count) {
    uint32_t acc[LIMBS]={0}, base[LIMBS];
    for (size_t i=0; i<count; ++i) base[i]=a[i];
    for (size_t i=0; i<count; ++i) {
        for (unsigned bit=0; bit<32; ++bit) {
            if ((b[i] >> bit) & 1u) add_mod(acc,base,n,count);
            add_mod(base,base,n,count);
        }
    }
    for (size_t i=0; i<count; ++i) out[i]=acc[i];
}
static bool public_operation(const struct aether_rsa_public *key, const uint8_t *sig,
                             size_t length, uint8_t *encoded) {
    if (!key || !sig || !encoded || !valid_size(key->length) || length!=key->length ||
        !(key->modulus[0]&0x80u) || !(key->modulus[length-1]&1u)) return false;
    size_t count=length/4;
    uint32_t n[LIMBS], original[LIMBS], result[LIMBS];
    for (size_t i=0; i<count; ++i) {
        size_t at=length-4u*(i+1u);
        n[i]=(uint32_t)key->modulus[at]<<24 | (uint32_t)key->modulus[at+1]<<16 |
             (uint32_t)key->modulus[at+2]<<8 | key->modulus[at+3];
        original[i]=(uint32_t)sig[at]<<24 | (uint32_t)sig[at+1]<<16 |
                    (uint32_t)sig[at+2]<<8 | sig[at+3];
        result[i]=original[i];
    }
    if (compare(original,n,count)>=0) return false;
    /* 65537 = 2^16 + 1. */
    for (unsigned i=0; i<16; ++i) multiply_mod(result,result,result,n,count);
    multiply_mod(result,result,original,n,count);
    for (size_t i=0; i<count; ++i) {
        size_t at=length-4u*(i+1u);
        encoded[at]=(uint8_t)(result[i]>>24); encoded[at+1]=(uint8_t)(result[i]>>16);
        encoded[at+2]=(uint8_t)(result[i]>>8); encoded[at+3]=(uint8_t)result[i];
    }
    return true;
}

bool aether_rsa_verify_pkcs1_sha256(const struct aether_rsa_public *key,
    const uint8_t hash[32], const uint8_t *signature, size_t length) {
    static const uint8_t prefix[]={0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,
        0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    uint8_t encoded[AETHER_RSA_MAX_BYTES];
    if (!hash || !public_operation(key,signature,length,encoded)) return false;
    size_t separator=length-sizeof(prefix)-32u-1u;
    if (separator<10 || encoded[0]!=0 || encoded[1]!=1 || encoded[separator]!=0) return false;
    for (size_t i=2; i<separator; ++i) if (encoded[i]!=0xff) return false;
    return aether_crypto_equal(encoded+separator+1,prefix,sizeof(prefix)) &&
           aether_crypto_equal(encoded+separator+1+sizeof(prefix),hash,32);
}

bool aether_rsa_verify_pss_sha256(const struct aether_rsa_public *key,
    const uint8_t hash[32], const uint8_t *signature, size_t length) {
    uint8_t encoded[AETHER_RSA_MAX_BYTES], db[AETHER_RSA_MAX_BYTES] = {0}, mask[32], expected[32];
    if (!hash || !public_operation(key,signature,length,encoded)) return false;
    /* emBits = modulusBits - 1, SHA-256, MGF1-SHA-256, salt length 32. */
    size_t db_length=length-33u;
    const uint8_t *h=encoded+db_length;
    if ((encoded[0]&0x80u) || encoded[length-1]!=0xbc) return false;
    for (size_t at=0, counter=0; at<db_length; ++counter) {
        uint8_t input[36];
        for (size_t i=0; i<32; ++i) input[i]=h[i];
        input[32]=(uint8_t)(counter>>24); input[33]=(uint8_t)(counter>>16);
        input[34]=(uint8_t)(counter>>8); input[35]=(uint8_t)counter;
        if (!aether_sha256_hash(input,sizeof(input),mask)) return false;
        for (size_t i=0; i<32 && at<db_length; ++i,++at) db[at]=encoded[at]^mask[i];
    }
    db[0]&=0x7fu;
    size_t delimiter=db_length-33u;
    for (size_t i=0; i<delimiter; ++i) if (db[i]) return false;
    if (db[delimiter]!=1) return false;
    static const uint8_t zeros[8]={0};
    struct aether_sha256 ctx;
    aether_sha256_init(&ctx);
    if (!aether_sha256_update(&ctx,zeros,sizeof(zeros)) ||
        !aether_sha256_update(&ctx,hash,32) ||
        !aether_sha256_update(&ctx,db+delimiter+1,32)) return false;
    aether_sha256_final(&ctx,expected);
    return aether_crypto_equal(expected,h,32);
}
