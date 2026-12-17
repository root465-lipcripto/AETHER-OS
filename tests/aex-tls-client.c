#include "aether.h"
#include "tls13_client.h"
#include "x509_verify.h"
#include "tls_trust_file.h"
#include "tls_fixture.h"

/* The host TLS fixture is authenticated with the AFS trust bundle and RTC. */
static struct aether_tls13_client client;
static struct aether_tls_trust_file trust;
static uint8_t record[AETHER_TLS13_RECORD_MAX], output[AETHER_TLS13_RECORD_MAX];
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    return aether_crypto_equal(a,b,n);
}
static bool feed(const uint8_t *source, size_t length) {
    if (length>sizeof(record)) return false;
    for (size_t i=0; i<length; ++i) record[i]=source[i];
    return aether_tls13_client_feed(&client,record,length);
}
static uint64_t failed(void) {
    aether_write("AETHER USER TEST FAILED\n",sizeof("AETHER USER TEST FAILED\n")-1u);
    return 1;
}
uint64_t aether_main(void) {
    struct aether_tls13_auth auth={&trust.store,aether_x509_store_chain,aether_x509_store_signature};
    size_t size=0;
    if (aether_tls_trust_open(&trust)!=AETHER_TLS_TRUST_OK || trust.length!=FIXTURE_BUNDLE_SIZE ||
        !aether_tls13_client_start(&client,"localhost.test",fixture_entropy,auth,output,sizeof(output),&size) ||
        size!=sizeof(fixture_hello) || !equal(output,fixture_hello,size)) return failed();
    for (size_t i=0; i<sizeof(fixture_records)/sizeof(fixture_records[0]); ++i)
        if (!feed(fixture_records[i].data,fixture_records[i].size)) return failed();
    if (client.state!=AETHER_TLS13_SEND_FINISHED ||
        !aether_tls13_client_finish(&client,output,sizeof(output),&size) ||
        size!=sizeof(fixture_finished) || !equal(output,fixture_finished,size)) return failed();
    static const char request[]="GET / HTTP/1.1\r\nHost: localhost.test\r\n\r\n";
    if (!aether_tls13_client_write(&client,request,sizeof(request)-1u,output,sizeof(output),&size) ||
        size!=sizeof(fixture_application) || !equal(output,fixture_application,size)) return failed();
    for (size_t i=0; i<sizeof(fixture_response); ++i) record[i]=fixture_response[i];
    if (!aether_tls13_client_read(&client,record,sizeof(fixture_response),&size) ||
        size!=sizeof(fixture_plaintext) || !equal(record+5,fixture_plaintext,size)) return failed();
    aether_tls13_client_clear(&client);
    aether_tls_trust_close(&trust);
    if (trust.data || trust.length || trust.store.bundle) return failed();
    aether_write("AETHER TLS HANDSHAKE OK\n",sizeof("AETHER TLS HANDSHAKE OK\n")-1u);
    return UINT64_C(0x4145582d52554e31);
}
