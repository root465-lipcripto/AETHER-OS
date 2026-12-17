#ifndef AETHER_TEST_CRYPTO_VECTORS_H
#define AETHER_TEST_CRYPTO_VECTORS_H
#include "sha256.h"
#include "tls13_keys.h"
#include "chacha20_poly1305.h"
#include "tls13_record.h"
#include "x25519.h"

static unsigned nibble(char c) { return c>='0' && c<='9' ? (unsigned)(c-'0') : (unsigned)(c-'a')+10u; }
static void unhex(const char *s, uint8_t *out, size_t n) {
    for (size_t i=0; i<n; ++i) out[i]=(uint8_t)(16u*nibble(s[2*i])+nibble(s[2*i+1]));
}
static bool matches(const uint8_t *bytes, const char *hex, size_t n) {
    for (size_t i=0; i<n; ++i)
        if (bytes[i]!=(uint8_t)(16u*nibble(hex[2*i])+nibble(hex[2*i+1]))) return false;
    return true;
}
#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)
static int x25519_vectors(void) {
    uint8_t alice[32], bob[32], ap[32], bp[32], shared[32], zero[32]={0};
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a",alice,32);
    unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb",bob,32);
    CHECK(aether_x25519_public(ap,alice) && aether_x25519_public(bp,bob));
    CHECK(matches(ap,"8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a",32));
    CHECK(matches(bp,"de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f",32));
    CHECK(aether_x25519(shared,alice,bp));
    CHECK(matches(shared,"4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",32));
    CHECK(aether_x25519(shared,bob,ap));
    CHECK(matches(shared,"4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",32));
    CHECK(!aether_x25519(shared,alice,zero));
    /* The top bit of the encoded u-coordinate is ignored. */
    bp[31]^=128u;
    CHECK(aether_x25519(shared,alice,bp));
    CHECK(matches(shared,"4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",32));
    aether_crypto_clear(alice,sizeof(alice)); aether_crypto_clear(bob,sizeof(bob));
    aether_crypto_clear(shared,sizeof(shared)); return 0;
}
static int record_vectors(void) {
    uint8_t key[32], nonce[12], aad[12], cipher[114], plain[114], tag[16];
    for (unsigned i=0; i<32; ++i) key[i]=(uint8_t)(0x80+i);
    unhex("070000004041424344454647",nonce,12);
    unhex("50515253c0c1c2c3c4c5c6c7",aad,12);
    static const char message[]="Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    CHECK(sizeof(message)-1==sizeof(cipher));
    CHECK(aether_chacha20_poly1305_seal(key,nonce,aad,12,message,114,cipher,tag));
    CHECK(matches(cipher,
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116",114));
    CHECK(matches(tag,"1ae10b594f09e26a7e902ecbd0600691",16));
    tag[0]^=1;
    for (unsigned i=0; i<sizeof(plain); ++i) plain[i]=0x55;
    CHECK(!aether_chacha20_poly1305_open(key,nonce,aad,12,cipher,114,tag,plain));
    CHECK(plain[0]==0x55 && plain[113]==0x55);
    tag[0]^=1;
    CHECK(aether_chacha20_poly1305_open(key,nonce,aad,12,cipher,114,tag,plain));
    for (unsigned i=0; i<sizeof(plain); ++i) CHECK(plain[i]==(uint8_t)message[i]);

    struct aether_tls13_record sender, receiver;
    CHECK(aether_tls13_record_init(&sender,key) && aether_tls13_record_init(&receiver,key));
    uint8_t record[256], saved[256], type;
    size_t size=0, content=0;
    CHECK(!aether_tls13_record_seal(&sender,23,message,114,0,record,5,&size));
    CHECK(sender.sequence==0);
    CHECK(aether_tls13_record_seal(&sender,22,message,114,17,record,sizeof(record),&size));
    CHECK(size==153 && sender.sequence==1);
    for (size_t i=0; i<size; ++i) saved[i]=record[i];
    CHECK(aether_tls13_record_open(&receiver,record,size,&type,&content));
    CHECK(type==22 && content==114 && receiver.sequence==1);
    for (size_t i=0; i<content; ++i) CHECK(record[5+i]==(uint8_t)message[i]);
    CHECK(!aether_tls13_record_open(&receiver,saved,size,&type,&content));
    CHECK(!receiver.active);
    CHECK(aether_tls13_record_init(&receiver,key));
    saved[size-1]^=1;
    CHECK(!aether_tls13_record_open(&receiver,saved,size,&type,&content) && !receiver.active);
    saved[size-1]^=1;
    CHECK(aether_tls13_record_init(&receiver,key));
    saved[1]=2;
    CHECK(!aether_tls13_record_open(&receiver,saved,size,&type,&content) && !receiver.active);
    CHECK(aether_tls13_record_seal(&sender,23,NULL,0,0,record,sizeof(record),&size));
    CHECK(aether_tls13_record_init(&receiver,key));
    CHECK(!aether_tls13_record_open(&receiver,record,size,&type,&content));
    CHECK(aether_tls13_record_init(&sender,key) && aether_tls13_record_init(&receiver,key));
    sender.sequence=UINT64_MAX; receiver.sequence=UINT64_MAX;
    CHECK(aether_tls13_record_seal(&sender,23,NULL,0,0,record,sizeof(record),&size));
    CHECK(!sender.active && aether_tls13_record_open(&receiver,record,size,&type,&content));
    CHECK(!receiver.active && type==23 && content==0);
    aether_tls13_record_clear(&sender); aether_tls13_record_clear(&receiver);
    return 0;
}
static int crypto_vectors(void) {
    uint8_t out[64], key[32], hash[32], shared[32], salt[13], ikm[22], info[10];
    CHECK(aether_sha256_hash(NULL,0,out));
    CHECK(matches(out,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",32));
    CHECK(aether_sha256_hash("abc",3,out));
    CHECK(matches(out,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",32));
    struct aether_sha256 ctx;
    aether_sha256_init(&ctx);
    uint8_t a[1000]; for (unsigned i=0; i<sizeof(a); ++i) a[i]='a';
    for (unsigned i=0; i<1000; ++i) CHECK(aether_sha256_update(&ctx,a,sizeof(a)));
    aether_sha256_final(&ctx,out);
    CHECK(matches(out,"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",32));
    CHECK(!aether_sha256_hash(NULL,1,out));
    uint8_t hkey[20]; for (unsigned i=0; i<20; ++i) hkey[i]=0x0b;
    CHECK(aether_hmac_sha256(hkey,20,"Hi There",8,out));
    CHECK(matches(out,"b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",32));
    for (unsigned i=0; i<22; ++i) ikm[i]=0x0b;
    for (unsigned i=0; i<13; ++i) salt[i]=(uint8_t)i;
    for (unsigned i=0; i<10; ++i) info[i]=(uint8_t)(0xf0+i);
    CHECK(aether_hkdf_sha256_extract(salt,sizeof(salt),ikm,sizeof(ikm),key));
    CHECK(matches(key,"077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5",32));
    CHECK(aether_hkdf_sha256_expand(key,info,sizeof(info),out,42));
    CHECK(matches(out,"3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865",42));
    CHECK(!aether_hkdf_sha256_expand(key,NULL,0,out,8161));
    CHECK(!aether_hkdf_sha256_expand(key,NULL,1,out,1));
    unhex("8bd4054fb55b9d63fdfbacf9f04b9f0d35e6d63f537563efd46272900f89492d",shared,32);
    unhex("860c06edc07858ee8e78f0e7428c58edd6b43f2ca3e6e95f02ed063cf0e1cad8",hash,32);
    struct aether_tls13_handshake_keys hs;
    uint8_t zero[32]={0};
    CHECK(!aether_tls13_handshake(zero,hash,&hs));
    CHECK(aether_tls13_handshake(shared,hash,&hs));
    CHECK(matches(hs.client,"b3eddb126e067f35a780b3abf45e2d8f3b1a950738f52e9600746a0e27a55a21",32));
    CHECK(matches(hs.server,"b67b7d690cc16c4e75e54213cb2d37b4e9c912bcded9105d42befd59d391ad38",32));
    CHECK(matches(hs.main_secret,"18df06843d13a08bf2a449844c5f8a478001bc4d4c627984d5a41da8d0402919",32));
    uint8_t iv[12];
    CHECK(aether_tls13_traffic_key(hs.server,out,16,iv,12));
    CHECK(matches(out,"3fce516009c21727d0f2e4e86ee403bc",16));
    CHECK(matches(iv,"5d313eb2671276ee13000b30",12));
    CHECK(aether_tls13_expand_label(hs.server,"finished",NULL,0,out,32));
    CHECK(matches(out,"008d3b66f816ea559f96b537e885c31fc068bf492c652f01f288a1d8cdc19fc8",32));
    CHECK(aether_tls13_finished(hs.server,hash,out));
    CHECK(aether_tls13_verify_finished(hs.server,hash,out));
    out[0]^=1; CHECK(!aether_tls13_verify_finished(hs.server,hash,out));
    unhex("9608102a0f1ccc6db6250b7b7e417b1a000eaada3daae4777a7686c9ff83df13",hash,32);
    struct aether_tls13_application_keys app;
    CHECK(aether_tls13_application(hs.main_secret,hash,&app));
    CHECK(matches(app.client,"9e40646ce79a7f9dc05af8889bce6552875afa0b06df0087f792ebb7c17504a5",32));
    CHECK(matches(app.server,"a11af9f05531f856ad47116b45a950328204b4f44bfb6b3a4b4f1f3fcb631643",32));
    CHECK(matches(app.exporter,"fe22f881176eda18eb8f44529e6792c50c9a3f89452f68d8ae311b4309d3cf50",32));
    CHECK(aether_tls13_traffic_update(app.server,out));
    CHECK(!aether_crypto_equal(out,app.server,32));
    CHECK(!aether_tls13_expand_label(key,"",NULL,0,out,32));
    CHECK(!aether_tls13_expand_label(key,"key",NULL,256,out,32));
    aether_crypto_clear(&hs,sizeof(hs)); aether_crypto_clear(&app,sizeof(app));
    aether_crypto_clear(key,sizeof(key)); aether_crypto_clear(shared,sizeof(shared));
    int result=record_vectors();
    return result ? result : x25519_vectors();
}
#undef CHECK
#endif
