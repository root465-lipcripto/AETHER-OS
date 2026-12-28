#include "http_transport.h"
#include "tls13_client.h"
#include "tls_trust_file.h"

/* TLS records can span arbitrary TCP reads. Keep unread bytes between records. */
struct https_session {
    struct aether_tls13_client client;
    struct aether_tls_trust_file trust;
    uint8_t incoming[AETHER_TLS13_RECORD_MAX], outgoing[AETHER_TLS13_RECORD_MAX];
    uint8_t inbox[62], entropy[96], request[AETHER_HTTP_REQUEST_MAX];
    size_t begin, end;
};
static bool receive_bytes(struct http_transport *t, struct https_session *s,
                          uint8_t *out, size_t length) {
    for (size_t i=0; i<length;) {
        if (s->begin==s->end) {
            if (read_transport(t,s->inbox,sizeof(s->inbox),&s->end)!=1) return false;
            s->begin=0;
        }
        size_t n=s->end-s->begin;
        if (n>length-i) n=length-i;
        for (size_t j=0; j<n; ++j) out[i+j]=s->inbox[s->begin+j];
        s->begin+=n; i+=n;
    }
    return true;
}
static bool receive_record(struct http_transport *t, struct https_session *s, size_t *length) {
    if (!receive_bytes(t,s,s->incoming,5)) return false;
    size_t n=(size_t)s->incoming[3]<<8|s->incoming[4];
    if (n>AETHER_TLS13_RECORD_MAX-5u) return false;
    if (!receive_bytes(t,s,s->incoming+5,n)) return false;
    *length=n+5; return true;
}
enum aether_http_result aether_https_get_ipv6(uint64_t service, const uint8_t address[16],
    uint16_t local_port, uint16_t remote_port, const char *hostname, const char *authority,
    const char *target, uint64_t timeout, uint8_t *body, size_t capacity,
    struct aether_http_response *response) {
    if (!service || !address || !local_port || !remote_port || !hostname || !timeout ||
        !response || (!body && capacity)) return AETHER_HTTP_BAD_ARGUMENT;
    *response=(struct aether_http_response){0};
    size_t pages=(sizeof(struct https_session)+AETHER_PAGE_SIZE-1u)/AETHER_PAGE_SIZE;
    struct https_session *s=aether_memory_map(pages);
    if (!s) return AETHER_HTTP_TRANSPORT;
    /* Mappings are zero filled. Initialize ownership fields explicitly. */
    s->trust=(struct aether_tls_trust_file){0};
    s->begin=s->end=0;
    struct http_transport t={.service=service,.start=clock_ticks(),.timeout=timeout};
    enum aether_http_result status=AETHER_HTTP_BAD_ARGUMENT;
    size_t n=0, request=aether_http_get_request(authority,target,s->request,sizeof(s->request));
    if (!request) goto done;
    status=AETHER_HTTP_NO_TRUST;
    if (aether_tls_trust_open(&s->trust)!=AETHER_TLS_TRUST_OK) goto done;
    status=AETHER_HTTP_NO_ENTROPY;
    if (aether_call2(AETHER_SYS_RANDOM,(uintptr_t)s->entropy,64)!=64 ||
        aether_call2(AETHER_SYS_RANDOM,(uintptr_t)(s->entropy+64),32)!=32) goto done;
    status=open_transport(&t,address,local_port,remote_port);
    if (status!=AETHER_HTTP_OK) goto done;
    status=AETHER_HTTP_TLS;
    struct aether_tls13_auth auth={&s->trust.store,aether_x509_store_chain,aether_x509_store_signature};
    if (!aether_tls13_client_start(&s->client,hostname,s->entropy,auth,s->outgoing,
                                   sizeof(s->outgoing),&n)) goto done;
    aether_crypto_clear(s->entropy,sizeof(s->entropy));
    if (!write_transport(&t,s->outgoing,n)) { status=failure(&t); goto done; }
    while (s->client.state!=AETHER_TLS13_SEND_FINISHED) {
        if (!receive_record(&t,s,&n)) { status=failure(&t); goto done; }
        if (!aether_tls13_client_feed(&s->client,s->incoming,n)) goto done;
    }
    if (!aether_tls13_client_finish(&s->client,s->outgoing,sizeof(s->outgoing),&n)) goto done;
    if (!write_transport(&t,s->outgoing,n)) { status=failure(&t); goto done; }
    if (!aether_tls13_client_write(&s->client,s->request,request,s->outgoing,
                                   sizeof(s->outgoing),&n)) goto done;
    if (!write_transport(&t,s->outgoing,n)) { status=failure(&t); goto done; }
    struct aether_http_parser parser;
    aether_http_parser_init(&parser,body,capacity);
    for (;;) {
        if (!receive_record(&t,s,&n)) { status=failure(&t); goto done; }
        size_t content;
        if (!aether_tls13_client_read(&s->client,s->incoming,n,&content)) goto done;
        if (s->client.update_pending) {
            if (!aether_tls13_client_control(&s->client,s->outgoing,sizeof(s->outgoing),&n)) goto done;
            if (!write_transport(&t,s->outgoing,n)) { status=failure(&t); goto done; }
        }
        enum aether_http_parse_result parsed=AETHER_HTTP_MORE;
        if (s->client.peer_closed) parsed=aether_http_eof(&parser);
        else if (content) parsed=aether_http_feed(&parser,s->incoming+5,content,0);
        if (parsed==AETHER_HTTP_MORE) continue;
        if (parsed==AETHER_HTTP_LIMIT) status=AETHER_HTTP_TOO_LARGE;
        else if (parsed==AETHER_HTTP_INVALID) status=AETHER_HTTP_BAD_RESPONSE;
        else {
            response->status=parser.status; response->length=parser.length;
            for (size_t i=0; i<sizeof(response->location); ++i) response->location[i]=parser.location[i];
            status=AETHER_HTTP_OK;
        }
        break;
    }
    if (status==AETHER_HTTP_OK &&
        aether_tls13_client_close(&s->client,s->outgoing,sizeof(s->outgoing),&n))
        (void)write_transport(&t,s->outgoing,n);
done:
    if (t.pending || t.opened) finish(&t,status==AETHER_HTTP_OK);
    aether_tls13_client_clear(&s->client);
    aether_tls_trust_close(&s->trust);
    aether_crypto_clear(s->entropy,sizeof(s->entropy));
    (void)aether_memory_unmap(s);
    return status;
}
