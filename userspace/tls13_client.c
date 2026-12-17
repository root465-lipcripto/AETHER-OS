#include "tls13_client.h"
#include "tls13_keys.h"
#include "x25519.h"

static unsigned u16(const uint8_t *p) { return (unsigned)p[0]<<8|p[1]; }
static size_t u24(const uint8_t *p) { return (size_t)p[0]<<16|(size_t)p[1]<<8|p[2]; }
static void put16(uint8_t *p, unsigned n) { p[0]=(uint8_t)(n>>8); p[1]=(uint8_t)n; }
static void copy(uint8_t *d, const uint8_t *s, size_t n) { for (size_t i=0; i<n; ++i) d[i]=s[i]; }
static bool hostname_valid(const char *s, size_t *length) {
    if (!s) return false;
    size_t n=0, label=0;
    while (s[n]) {
        unsigned char c=(unsigned char)s[n];
        if (n>=AETHER_TLS13_HOST_MAX) return false;
        if (c=='.') {
            if (!label || s[n-1]=='-') return false;
            label=0;
        } else {
            if (!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
                  (c>='0' && c<='9') || c=='-') || (!label && c=='-') || ++label>63) return false;
        }
        ++n;
    }
    if (!n || !label || s[n-1]=='-') return false;
    *length=n; return true;
}
void aether_tls13_client_clear(struct aether_tls13_client *c) {
    if (c) aether_crypto_clear(c,sizeof(*c));
}
static bool fail(struct aether_tls13_client *c) {
    aether_tls13_client_clear(c);
    c->state=AETHER_TLS13_FAILED;
    return false;
}
static void digest(const struct aether_tls13_client *c, uint8_t out[32]) {
    struct aether_sha256 snapshot=c->transcript;
    aether_sha256_final(&snapshot,out);
}
/* The caller provides fresh entropy. The wire offer contains one cipher
   suite, one key share and one signature scheme. */
bool aether_tls13_client_start(struct aether_tls13_client *c, const char *hostname,
    const uint8_t entropy[96], struct aether_tls13_auth auth,
    uint8_t *r, size_t capacity, size_t *length) {
    size_t host_length;
    if (!c) return false;
    aether_tls13_client_clear(c);
    if (!hostname_valid(hostname,&host_length) || !entropy || !auth.chain || !auth.signature ||
        !r || !length || capacity<160u+host_length) return fail(c);
    uint8_t public_key[32];
    copy(c->private_key,entropy+64,32); copy(c->session_id,entropy+32,32);
    for (size_t i=0; i<host_length; ++i) c->hostname[i]=hostname[i];
    c->auth=auth;
    if (!aether_x25519_public(public_key,c->private_key)) return fail(c);
    size_t n=5;
    r[n++]=1; size_t hs_length=n; n+=3;
    put16(r+n,0x0303); n+=2; copy(r+n,entropy,32); n+=32;
    r[n++]=32; copy(r+n,c->session_id,32); n+=32;
    put16(r+n,2); n+=2; put16(r+n,0x1303); n+=2;
    r[n++]=1; r[n++]=0;
    size_t ext_length=n; n+=2; size_t ext_start=n;
    put16(r+n,0); n+=2; put16(r+n,(unsigned)(5+host_length)); n+=2;
    put16(r+n,(unsigned)(3+host_length)); n+=2; r[n++]=0;
    put16(r+n,(unsigned)host_length); n+=2;
    for (size_t i=0; i<host_length; ++i) r[n++]=(uint8_t)hostname[i];
    put16(r+n,43); n+=2; put16(r+n,3); n+=2; r[n++]=2; put16(r+n,0x0304); n+=2;
    put16(r+n,10); n+=2; put16(r+n,4); n+=2; put16(r+n,2); n+=2; put16(r+n,29); n+=2;
    put16(r+n,13); n+=2; put16(r+n,6); n+=2; put16(r+n,4); n+=2;
    put16(r+n,0x0804); n+=2; put16(r+n,0x0401); n+=2;
    put16(r+n,51); n+=2; put16(r+n,38); n+=2; put16(r+n,36); n+=2;
    put16(r+n,29); n+=2; put16(r+n,32); n+=2; copy(r+n,public_key,32); n+=32;
    put16(r+ext_length,(unsigned)(n-ext_start));
    size_t body=n-(hs_length+3); r[hs_length]=0; put16(r+hs_length+1,(unsigned)body);
    r[0]=22; r[1]=3; r[2]=1; put16(r+3,(unsigned)(n-5));
    aether_sha256_init(&c->transcript);
    if (!aether_sha256_update(&c->transcript,r+5,n-5)) return fail(c);
    c->state=AETHER_TLS13_SERVER_HELLO; *length=n;
    aether_crypto_clear(public_key,sizeof(public_key)); return true;
}
static bool server_hello(struct aether_tls13_client *c, const uint8_t *p, size_t n) {
    static const uint8_t retry[32]={
        0xcf,0x21,0xad,0x74,0xe5,0x9a,0x61,0x11,0xbe,0x1d,0x8c,0x02,0x1e,0x65,0xb8,0x91,
        0xc2,0xa2,0x11,0x16,0x7a,0xbb,0x8c,0x5e,0x07,0x9e,0x09,0xe2,0xc8,0xa8,0x33,0x9c
    };
    if (n<40 || u16(p)!=0x0303 || aether_crypto_equal(p+2,retry,32)) return false;
    size_t at=34;
    if (p[at++]!=32 || n-at<32 || !aether_crypto_equal(p+at,c->session_id,32)) return false;
    at+=32;
    if (n-at<5 || u16(p+at)!=0x1303 || p[at+2]!=0) return false;
    at+=3; size_t ext=u16(p+at); at+=2;
    if (ext!=n-at) return false;
    bool version=false, share=false; uint8_t peer[32];
    while (at<n) {
        if (n-at<4) return false;
        unsigned type=u16(p+at), size=u16(p+at+2); at+=4;
        if (size>n-at) return false;
        if (type==43 && !version && size==2 && u16(p+at)==0x0304) version=true;
        else if (type==51 && !share && size==36 && u16(p+at)==29 && u16(p+at+2)==32) {
            copy(peer,p+at+4,32); share=true;
        } else return false;
        at+=size;
    }
    if (!version || !share) return false;
    return true;
}
static bool extensions(const uint8_t *p, size_t n) {
    if (n<2 || u16(p)!=n-2) return false;
    size_t at=2; bool sni=false, groups=false;
    while (at<n) {
        if (n-at<4) return false;
        unsigned type=u16(p+at), size=u16(p+at+2); at+=4;
        if (size>n-at) return false;
        if (type==0 && !sni && size==0) sni=true;
        else if (type==10 && !groups && size>=4 && u16(p+at)==size-2 && !(size%2)) groups=true;
        else return false;
        at+=size;
    }
    return true;
}
static bool certificate(struct aether_tls13_client *c, const uint8_t *p, size_t n) {
    if (n<4 || p[0]!=0 || u24(p+1)!=n-4 || n==4) return false;
    size_t at=4; unsigned count=0;
    while (at<n) {
        if (++count>8 || n-at<5) return false;
        size_t size=u24(p+at); at+=3;
        if (!size || size>n-at || n-at-size<2) return false;
        at+=size;
        unsigned ext=u16(p+at); at+=2;
        /* No certificate extensions were requested. */
        if (ext) return false;
    }
    return c->auth.chain(c->auth.user,c->hostname,p+4,n-4);
}
static bool certificate_verify(struct aether_tls13_client *c, const uint8_t *p, size_t n) {
    if (n<5 || u16(p)!=0x0804 || u16(p+2)!=n-4) return false;
    static const char context[]="TLS 1.3, server CertificateVerify";
    uint8_t signed_data[64+sizeof(context)+32];
    for (unsigned i=0; i<64; ++i) signed_data[i]=0x20;
    for (size_t i=0; i<sizeof(context); ++i) signed_data[64+i]=(uint8_t)context[i];
    digest(c,signed_data+64+sizeof(context));
    bool ok=c->auth.signature(c->auth.user,0x0804,signed_data,sizeof(signed_data),p+4,n-4);
    aether_crypto_clear(signed_data,sizeof(signed_data)); return ok;
}
static bool process(struct aether_tls13_client *c) {
    uint8_t type=c->message[0], *p=c->message+4;
    size_t n=c->expected-4;
    if (c->state==AETHER_TLS13_SERVER_HELLO) {
        if (type!=2 || !server_hello(c,p,n)) return false;
        /* Locate the already validated key_share extension. */
        size_t at=72; /* version, random, session ID, suite, compression, extensions length */
        while (at<n && u16(p+at)!=51) at+=4+u16(p+at+2);
        if (at>=n) return false;
        uint8_t shared[32], hash[32];
        struct aether_tls13_handshake_keys keys;
        bool ok=aether_x25519(shared,c->private_key,p+at+8) &&
            aether_sha256_update(&c->transcript,c->message,c->expected);
        digest(c,hash);
        ok=ok && aether_tls13_handshake(shared,hash,&keys) &&
            aether_tls13_record_init(&c->tx,keys.client) && aether_tls13_record_init(&c->rx,keys.server);
        if (ok) {
            copy(c->client_handshake,keys.client,32); copy(c->server_handshake,keys.server,32);
            copy(c->main_secret,keys.main_secret,32);
            c->state=AETHER_TLS13_EXTENSIONS;
        }
        aether_crypto_clear(c->private_key,32); aether_crypto_clear(shared,32);
        aether_crypto_clear(hash,32); aether_crypto_clear(&keys,sizeof(keys));
        return ok;
    }
    bool ok=false;
    if (c->state==AETHER_TLS13_EXTENSIONS && type==8 && extensions(p,n)) {
        c->state=AETHER_TLS13_CERTIFICATE; ok=true;
    } else if (c->state==AETHER_TLS13_CERTIFICATE && type==11 && certificate(c,p,n)) {
        c->state=AETHER_TLS13_CERT_VERIFY; ok=true;
    } else if (c->state==AETHER_TLS13_CERT_VERIFY && type==15 && certificate_verify(c,p,n)) {
        c->state=AETHER_TLS13_SERVER_FINISHED; ok=true;
    } else if (c->state==AETHER_TLS13_SERVER_FINISHED && type==20 && n==32) {
        uint8_t hash[32]; digest(c,hash);
        ok=aether_tls13_verify_finished(c->server_handshake,hash,p);
        aether_crypto_clear(hash,sizeof(hash));
        if (ok) {
            struct aether_tls13_application_keys keys;
            ok=aether_sha256_update(&c->transcript,c->message,c->expected);
            digest(c,hash);
            ok=ok && aether_tls13_application(c->main_secret,hash,&keys);
            if (ok) {
                copy(c->client_application,keys.client,32);
                copy(c->server_application,keys.server,32);
                c->state=AETHER_TLS13_SEND_FINISHED;
            }
            aether_crypto_clear(&keys,sizeof(keys)); aether_crypto_clear(hash,sizeof(hash));
            return ok;
        }
    }
    if (!ok) return false;
    return aether_sha256_update(&c->transcript,c->message,c->expected);
}

static bool handshake_bytes(struct aether_tls13_client *c, const uint8_t *p, size_t n,
                            bool plaintext) {
    while (n) {
        size_t target=c->expected ? c->expected : 4u;
        size_t take=target-c->used;
        if (take>n) take=n;
        copy(c->message+c->used,p,take);
        c->used+=take; p+=take; n-=take;
        if (!c->expected && c->used==4) {
            size_t body=u24(c->message+1);
            if (body>AETHER_TLS13_HANDSHAKE_MAX) return false;
            c->expected=body+4u;
        }
        if (c->expected && c->used==c->expected) {
            if (!process(c)) return false;
            c->used=0; c->expected=0;
            /* A key change must occur at a record boundary. */
            if ((plaintext || c->state==AETHER_TLS13_SEND_FINISHED) && n) return false;
        }
    }
    return true;
}
bool aether_tls13_client_feed(struct aether_tls13_client *c, uint8_t *r, size_t length) {
    if (!c) return false;
    if (c->state<AETHER_TLS13_SERVER_HELLO || c->state>AETHER_TLS13_SERVER_FINISHED ||
        !r || length<5 || r[1]!=3 || r[2]!=3 || u16(r+3)!=length-5) return fail(c);
    if (r[0]==20 && length==6 && r[5]==1 && !c->used) return true;
    if (c->state==AETHER_TLS13_SERVER_HELLO) {
        if (r[0]!=22 || length<=5 || length-5>16384 ||
            !handshake_bytes(c,r+5,length-5,true)) return fail(c);
    } else {
        uint8_t type; size_t n;
        if (!aether_tls13_record_open(&c->rx,r,length,&type,&n) ||
            type!=AETHER_TLS13_HANDSHAKE ||
            !handshake_bytes(c,r+5,n,false)) return fail(c);
    }
    return true;
}
bool aether_tls13_client_finish(struct aether_tls13_client *c,
    uint8_t *record, size_t capacity, size_t *length) {
    if (!c || c->state!=AETHER_TLS13_SEND_FINISHED || !record || !length || capacity<58) return false;
    uint8_t message[36]={20,0,0,32}, hash[32];
    digest(c,hash);
    bool ok=aether_tls13_finished(c->client_handshake,hash,message+4) &&
        aether_tls13_record_seal(&c->tx,AETHER_TLS13_HANDSHAKE,message,sizeof(message),0,
                               record,capacity,length) &&
        aether_tls13_record_init(&c->tx,c->client_application) &&
        aether_tls13_record_init(&c->rx,c->server_application);
    aether_crypto_clear(message,sizeof(message)); aether_crypto_clear(hash,sizeof(hash));
    if (!ok) return fail(c);
    aether_crypto_clear(c->client_handshake,32); aether_crypto_clear(c->server_handshake,32);
    aether_crypto_clear(c->main_secret,32); aether_crypto_clear(c->message,sizeof(c->message));
    c->state=AETHER_TLS13_CONNECTED; return true;
}
bool aether_tls13_client_write(struct aether_tls13_client *c, const void *data,
    size_t length, uint8_t *record, size_t capacity, size_t *record_length) {
    return c && c->state==AETHER_TLS13_CONNECTED && !c->update_pending && !c->sent_close &&
        aether_tls13_record_seal(&c->tx,AETHER_TLS13_APPLICATION,data,length,0,
                                 record,capacity,record_length);
}
static bool update_secret(uint8_t secret[32], struct aether_tls13_record *record) {
    uint8_t next[32];
    bool ok=aether_tls13_traffic_update(secret,next) && aether_tls13_record_init(record,next);
    if (ok) copy(secret,next,32);
    aether_crypto_clear(next,sizeof(next));
    return ok;
}
static bool ticket_valid(const uint8_t *p, size_t n) {
    /* Ticket lifetime, age add, nonce, ticket and extension vectors. Tickets
       are discarded because this client does not offer resumption. */
    if (n<13) return false;
    size_t at=8, nonce=p[at++];
    if (nonce>n-at) return false;
    at+=nonce;
    if (n-at<2) return false;
    size_t ticket=u16(p+at); at+=2;
    if (!ticket || ticket>n-at) return false;
    at+=ticket;
    if (n-at<2 || u16(p+at)!=n-at-2) return false;
    at+=2;
    while (at<n) {
        if (n-at<4) return false;
        size_t size=u16(p+at+2); at+=4;
        if (size>n-at) return false;
        at+=size;
    }
    return true;
}
static bool post_handshake(struct aether_tls13_client *c, const uint8_t *p, size_t n) {
    while (n) {
        size_t target=c->expected ? c->expected : 4u, take=target-c->used;
        if (take>n) take=n;
        copy(c->message+c->used,p,take); c->used+=take; p+=take; n-=take;
        if (!c->expected && c->used==4) {
            size_t body=u24(c->message+1);
            if (body>AETHER_TLS13_HANDSHAKE_MAX) return false;
            c->expected=body+4;
        }
        if (c->expected && c->used==c->expected) {
            uint8_t type=c->message[0]; size_t size=c->expected-4;
            if (type==4) {
                if (!ticket_valid(c->message+4,size)) return false;
            } else if (type==24) {
                /* Key changes must coincide with a record boundary. */
                if (size!=1 || c->message[4]>1 || n || c->update_pending ||
                    !update_secret(c->server_application,&c->rx)) return false;
                c->update_pending=c->message[4]!=0;
            } else return false;
            c->used=c->expected=0;
        }
    }
    return true;
}
bool aether_tls13_client_read(struct aether_tls13_client *c, uint8_t *record,
    size_t length, size_t *content_length) {
    if (!c || c->state!=AETHER_TLS13_CONNECTED || c->peer_closed || !content_length) return false;
    uint8_t type; size_t size;
    if (!aether_tls13_record_open(&c->rx,record,length,&type,&size)) return fail(c);
    *content_length=0;
    if (type==AETHER_TLS13_HANDSHAKE) {
        if (!post_handshake(c,record+5,size)) return fail(c);
    } else if (type==AETHER_TLS13_ALERT) {
        if (c->used || size!=2 || record[5]!=1 || record[6]!=0) return fail(c);
        c->peer_closed=true;
    } else if (type==AETHER_TLS13_APPLICATION) {
        if (c->used) return fail(c);
        *content_length=size;
    } else return fail(c);
    return true;
}
bool aether_tls13_client_control(struct aether_tls13_client *c, uint8_t *record,
    size_t capacity, size_t *length) {
    static const uint8_t update[]={24,0,0,1,0};
    if (!c || c->state!=AETHER_TLS13_CONNECTED || !c->update_pending || c->sent_close) return false;
    if (!aether_tls13_record_seal(&c->tx,AETHER_TLS13_HANDSHAKE,update,sizeof(update),0,
                                  record,capacity,length)) return false;
    if (!update_secret(c->client_application,&c->tx)) return fail(c);
    c->update_pending=false; return true;
}
bool aether_tls13_client_close(struct aether_tls13_client *c, uint8_t *record,
    size_t capacity, size_t *length) {
    static const uint8_t alert[]={1,0};
    if (!c || c->state!=AETHER_TLS13_CONNECTED || c->sent_close) return false;
    if (!aether_tls13_record_seal(&c->tx,AETHER_TLS13_ALERT,alert,sizeof(alert),0,
                                  record,capacity,length)) return false;
    c->sent_close=true; aether_tls13_record_clear(&c->tx); return true;
}
