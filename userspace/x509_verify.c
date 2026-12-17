#include "x509_verify.h"
#include "sha256.h"

struct bytes { const uint8_t *p; size_t n; };
struct certificate {
    struct bytes tbs, signature, issuer, subject;
    struct aether_rsa_public key;
    uint64_t before, after;
    bool ca, constraints, usage, digital, cert_sign, eku, server, dns_match;
    int path_length;
};
static bool equal(struct bytes a, struct bytes b) {
    return a.n==b.n && aether_crypto_equal(a.p,b.p,a.n);
}
static bool is_oid(struct bytes value, const uint8_t *oid, size_t length) {
    return value.n==length && aether_crypto_equal(value.p,oid,length);
}
/* DER uses definite, shortest-form lengths. High tag numbers are not accepted. */
static bool take(struct bytes *in, unsigned tag, struct bytes *value, struct bytes *whole) {
    if (!in || in->n<2 || (in->p[0]&31u)==31u || (tag && in->p[0]!=tag)) return false;
    const uint8_t *p=in->p;
    size_t header=2, n=p[1];
    if (n&0x80u) {
        size_t count=n&0x7fu;
        if (!count || count>4 || count>in->n-2 || !p[2]) return false;
        n=0;
        for (size_t i=0; i<count; ++i) n=(n<<8)|p[2+i];
        if (n<128) return false;
        header+=count;
    }
    if (n>in->n-header) return false;
    if (value) { value->p=p+header; value->n=n; }
    if (whole) { whole->p=p; whole->n=header+n; }
    in->p+=header+n; in->n-=header+n;
    return true;
}
static bool integer(struct bytes *in, struct bytes *value) {
    if (!take(in,2,value,0) || !value->n || (value->p[0]&0x80u)) return false;
    if (value->n>1 && value->p[0]==0 && !(value->p[1]&0x80u)) return false;
    return true;
}
static const uint8_t rsa_oid[]={0x2a,0x86,0x48,0x86,0xf7,0x0d,1,1,1};
static const uint8_t sha_rsa_oid[]={0x2a,0x86,0x48,0x86,0xf7,0x0d,1,1,11};
static const uint8_t server_oid[]={0x2b,6,1,5,5,7,3,1};
static bool algorithm(struct bytes *in, const uint8_t *oid, size_t length) {
    struct bytes seq, id, null_value;
    return take(in,0x30,&seq,0) && take(&seq,6,&id,0) && is_oid(id,oid,length) &&
        take(&seq,5,&null_value,0) && !null_value.n && !seq.n;
}
static bool time_value(struct bytes *in, uint64_t *out) {
    if (!in->n || (in->p[0]!=0x17 && in->p[0]!=0x18)) return false;
    unsigned tag=in->p[0];
    struct bytes v;
    if (!take(in,tag,&v,0) || v.n!=(tag==0x17 ? 13u : 15u) || v.p[v.n-1]!='Z') return false;
    uint64_t number=0;
    for (size_t i=0; i<v.n-1; ++i) {
        if (v.p[i]<'0' || v.p[i]>'9') return false;
        number=number*10u+(v.p[i]-'0');
    }
    if (tag==0x17) {
        uint64_t year=number/UINT64_C(10000000000);
        number+=(year>=50 ? UINT64_C(19000000000000) : UINT64_C(20000000000000));
    }
    unsigned second=(unsigned)(number%100), minute=(unsigned)(number/100%100);
    unsigned hour=(unsigned)(number/10000%100), day=(unsigned)(number/1000000%100);
    unsigned month=(unsigned)(number/100000000%100), year=(unsigned)(number/10000000000ULL);
    static const unsigned days[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (year<1950 || year>9999 || !month || month>12 || hour>23 || minute>59 || second>59) return false;
    unsigned max=days[month];
    if (month==2 && year%4==0 && (year%100!=0 || year%400==0)) ++max;
    if (!day || day>max) return false;
    *out=number; return true;
}
static unsigned lower(unsigned c) { return c>='A' && c<='Z' ? c+('a'-'A') : c; }
static bool dns_name(const uint8_t *s, size_t n) {
    if (!s || !n || n>253) return false;
    size_t label=0;
    for (size_t i=0; i<n; ++i) {
        unsigned c=lower(s[i]);
        if (c=='.') {
            if (!label || s[i-1]=='-') return false;
            label=0;
        } else {
            if (!((c>='a' && c<='z') || (c>='0' && c<='9') || c=='-') ||
                (!label && c=='-') || ++label>63) return false;
        }
    }
    return label && s[n-1]!='-';
}
static bool ipv4_literal(const uint8_t *s, size_t n) {
    unsigned parts=0, value=0, digits=0;
    for (size_t i=0; i<=n; ++i) {
        if (i==n || s[i]=='.') {
            if (!digits || value>255) return false;
            ++parts; value=digits=0;
        } else {
            if (s[i]<'0' || s[i]>'9' || ++digits>3) return false;
            value=value*10u+(s[i]-'0');
        }
    }
    return parts==4;
}
static bool dns_match(struct bytes name, struct bytes host) {
    size_t skip=0;
    if (name.n>=3 && name.p[0]=='*' && name.p[1]=='.') {
        if (!dns_name(name.p+2,name.n-2)) return false;
        while (skip<host.n && host.p[skip]!='.') ++skip;
        if (!skip || skip==host.n) return false;
        name.p+=1; --name.n;
        host.p+=skip; host.n-=skip;
    } else if (!dns_name(name.p,name.n)) return false;
    if (name.n!=host.n) return false;
    for (size_t i=0; i<name.n; ++i) if (lower(name.p[i])!=lower(host.p[i])) return false;
    return true;
}
static bool basic(struct certificate *c, struct bytes v) {
    struct bytes seq, item;
    if (!take(&v,0x30,&seq,0) || v.n) return false;
    c->constraints=true;
    if (!seq.n) return true;
    if (seq.p[0]!=1 || !take(&seq,1,&item,0) || item.n!=1 || item.p[0]!=0xff) return false;
    c->ca=true;
    if (seq.n) {
        if (!integer(&seq,&item) || item.n>2 || (item.n==2 && item.p[0]!=0)) return false;
        c->path_length=item.p[item.n-1];
    }
    return !seq.n;
}
static bool key_usage(struct certificate *c, struct bytes v) {
    struct bytes bits;
    if (!take(&v,3,&bits,0) || v.n || bits.n<2 || bits.n>3 || bits.p[0]>7) return false;
    unsigned unused=bits.p[0];
    if ((bits.p[bits.n-1] & ((1u<<unused)-1u)) ||
        (bits.n==3 && (unused<7 || (bits.p[2]&0x7fu)))) return false;
    c->usage=true; c->digital=(bits.p[1]&0x80u)!=0; c->cert_sign=(bits.p[1]&4u)!=0;
    return true;
}
static bool alternative_names(struct certificate *c, struct bytes v, struct bytes host, bool critical) {
    struct bytes seq, name;
    if (!take(&v,0x30,&seq,0) || v.n || !seq.n) return false;
    while (seq.n) {
        unsigned tag=seq.p[0];
        if (tag!=0xa0 && tag!=0x81 && tag!=0x82 && tag!=0xa3 && tag!=0xa4 &&
            tag!=0xa5 && tag!=0x86 && tag!=0x87 && tag!=0x88) return false;
        if (!take(&seq,tag,&name,0)) return false;
        if (tag==0x82) {
            if (host.n && dns_match(name,host)) c->dns_match=true;
        } else if (critical) return false;
    }
    return true;
}
static bool extended_usage(struct certificate *c, struct bytes v) {
    struct bytes seq, oid;
    if (!take(&v,0x30,&seq,0) || v.n || !seq.n) return false;
    c->eku=true;
    while (seq.n) {
        if (!take(&seq,6,&oid,0) || !oid.n) return false;
        if (is_oid(oid,server_oid,sizeof(server_oid))) c->server=true;
    }
    return true;
}
static bool extensions(struct certificate *c, struct bytes v, struct bytes host) {
    struct bytes seq, ext, oid, value, flag, seen[32];
    size_t count=0;
    if (!take(&v,0x30,&seq,0) || v.n || !seq.n) return false;
    while (seq.n) {
        if (count==32 || !take(&seq,0x30,&ext,0) || !take(&ext,6,&oid,0) || !oid.n) return false;
        for (size_t i=0; i<count; ++i) if (equal(seen[i],oid)) return false;
        seen[count++]=oid;
        bool critical=false;
        if (ext.n && ext.p[0]==1) {
            if (!take(&ext,1,&flag,0) || flag.n!=1 || flag.p[0]!=0xff) return false;
            critical=true;
        }
        if (!take(&ext,4,&value,0) || ext.n) return false;
        if (oid.n==3 && oid.p[0]==0x55 && oid.p[1]==0x1d) {
            switch (oid.p[2]) {
            case 19: if (!basic(c,value)) return false; continue;
            case 15: if (!key_usage(c,value)) return false; continue;
            case 17: if (!alternative_names(c,value,host,critical)) return false; continue;
            case 37: if (!extended_usage(c,value)) return false; continue;
            /* Name constraints, policy mappings, policy constraints and
               inhibitAnyPolicy require path processing this profile lacks. */
            case 30: case 33: case 36: case 54: return false;
            default: break;
            }
        }
        if (critical) return false;
    }
    return true;
}
static bool public_key(struct bytes *in, struct aether_rsa_public *key) {
    struct bytes spki, bits, rsa, modulus, exponent;
    if (!take(in,0x30,&spki,0) || !algorithm(&spki,rsa_oid,sizeof(rsa_oid)) ||
        !take(&spki,3,&bits,0) || spki.n || bits.n<2 || bits.p[0]) return false;
    ++bits.p; --bits.n;
    if (!take(&bits,0x30,&rsa,0) || bits.n || !integer(&rsa,&modulus) ||
        !integer(&rsa,&exponent) || rsa.n || exponent.n!=3 ||
        exponent.p[0]!=1 || exponent.p[1]!=0 || exponent.p[2]!=1) return false;
    if (modulus.n>1 && !modulus.p[0]) { ++modulus.p; --modulus.n; }
    return aether_rsa_public_set(key,modulus.p,modulus.n,65537);
}
static bool parse(struct bytes der, struct bytes host, struct certificate *c) {
    struct bytes outer, tbs, version, number, validity, spki_bits, extensions_value;
    aether_crypto_clear(c,sizeof(*c)); c->path_length=-1;
    if (!take(&der,0x30,&outer,0) || der.n ||
        !take(&outer,0x30,&tbs,&c->tbs) ||
        !algorithm(&outer,sha_rsa_oid,sizeof(sha_rsa_oid)) ||
        !take(&outer,3,&spki_bits,0) || outer.n || spki_bits.n<2 || spki_bits.p[0]) return false;
    c->signature.p=spki_bits.p+1; c->signature.n=spki_bits.n-1;
    if (!take(&tbs,0xa0,&version,0) || !integer(&version,&number) || version.n ||
        number.n!=1 || number.p[0]!=2 || !integer(&tbs,&number) ||
        number.n>20 || (number.n==1 && !number.p[0]) ||
        !algorithm(&tbs,sha_rsa_oid,sizeof(sha_rsa_oid))) return false;
    struct bytes name;
    if (!take(&tbs,0x30,&name,&c->issuer) || !name.n ||
        !take(&tbs,0x30,&validity,0) || !time_value(&validity,&c->before) ||
        !time_value(&validity,&c->after) || validity.n || c->before>c->after ||
        !take(&tbs,0x30,&name,&c->subject) || !name.n || !public_key(&tbs,&c->key)) return false;
    if (tbs.n) {
        if (!take(&tbs,0xa3,&extensions_value,0) || tbs.n ||
            !extensions(c,extensions_value,host)) return false;
    }
    return true;
}
static bool signed_by(const struct certificate *child, const struct certificate *parent) {
    uint8_t hash[32];
    return equal(child->issuer,parent->subject) &&
        aether_sha256_hash(child->tbs.p,child->tbs.n,hash) &&
        aether_rsa_verify_pkcs1_sha256(&parent->key,hash,child->signature.p,child->signature.n);
}
static bool valid_at(const struct certificate *c, uint64_t now) {
    return now>=c->before && now<=c->after;
}
static bool authority(const struct certificate *c, unsigned below) {
    return c->constraints && c->ca && c->usage && c->cert_sign &&
        (c->path_length<0 || below<=(unsigned)c->path_length) && (!c->eku || c->server);
}
void aether_x509_auth_clear(struct aether_x509_auth *auth) {
    if (auth) aether_crypto_clear(auth,sizeof(*auth));
}
bool aether_x509_auth_init(struct aether_x509_auth *auth, const uint8_t *root,
                            size_t root_length, uint64_t utc) {
    if (!auth) return false;
    aether_x509_auth_clear(auth);
    if (!root || !root_length || root_length>AETHER_X509_MAX_CERT || !utc) return false;
    auth->root=root; auth->root_length=root_length; auth->utc=utc;
    return true;
}
static void clear_leaf(struct aether_x509_auth *auth) {
    auth->verified=false;
    aether_crypto_clear(&auth->leaf,sizeof(auth->leaf));
}
bool aether_x509_chain(void *opaque, const char *hostname, const uint8_t *entries, size_t length) {
    struct aether_x509_auth *auth=opaque;
    if (!auth) return false;
    clear_leaf(auth);
    if (!auth->root || !auth->root_length || !auth->utc || !hostname || !entries) return false;
    size_t host_length=0;
    while (host_length<=253 && hostname[host_length]) ++host_length;
    struct bytes host={(const uint8_t *)hostname,host_length};
    if (!dns_name(host.p,host.n) || ipv4_literal(host.p,host.n)) return false;
    struct bytes chain[AETHER_X509_MAX_CHAIN], root={auth->root,auth->root_length};
    size_t count=0, at=0;
    while (at<length) {
        if (count==AETHER_X509_MAX_CHAIN || length-at<5) return false;
        size_t n=(size_t)entries[at]<<16 | (size_t)entries[at+1]<<8 | entries[at+2];
        at+=3;
        if (!n || n>AETHER_X509_MAX_CERT || n>length-at || length-at-n<2) return false;
        chain[count++]=(struct bytes){entries+at,n};
        at+=n;
        if (entries[at] || entries[at+1]) return false;
        at+=2;
    }
    if (!count) return false;
    if (!equal(chain[count-1],root)) {
        if (count==AETHER_X509_MAX_CHAIN) return false;
        chain[count++]=root;
    }
    if (count<2) return false;
    for (size_t i=0; i<count; ++i)
        for (size_t j=0; j<i; ++j) if (equal(chain[i],chain[j])) return false;

    struct certificate child, parent;
    for (size_t i=0; i+1<count; ++i) {
        if (!parse(chain[i],host,&child) || !valid_at(&child,auth->utc) ||
            !parse(chain[i+1],host,&parent) || !valid_at(&parent,auth->utc) ||
            !authority(&parent,(unsigned)i) || !signed_by(&child,&parent)) goto fail;
        if (!i) {
            if (child.ca || (child.usage && (!child.digital || child.cert_sign)) ||
                (child.eku && !child.server) || !child.dns_match ||
                !aether_rsa_public_set(&auth->leaf,child.key.modulus,child.key.length,65537)) goto fail;
        }
    }
    /* This restricted profile requires a self-signed, pinned CA anchor. */
    if (!equal(parent.issuer,parent.subject) || !signed_by(&parent,&parent)) goto fail;
    auth->verified=true;
    return true;
fail:
    clear_leaf(auth);
    return false;
}
bool aether_x509_signature(void *opaque, uint16_t scheme, const uint8_t *data, size_t length,
                            const uint8_t *signature, size_t signature_length) {
    struct aether_x509_auth *auth=opaque;
    uint8_t hash[32];
    return auth && auth->verified && scheme==0x0804 && data &&
        aether_sha256_hash(data,length,hash) &&
        aether_rsa_verify_pss_sha256(&auth->leaf,hash,signature,signature_length);
}

bool aether_x509_anchor_supported(const uint8_t *der, size_t length) {
    struct certificate root;
    struct bytes empty={0,0}, encoded={der,length};
    return der && length && length<=AETHER_X509_MAX_CERT &&
        parse(encoded,empty,&root) && authority(&root,0) &&
        equal(root.issuer,root.subject) && signed_by(&root,&root);
}
static bool store_entry(const uint8_t **p, size_t *remaining, struct bytes *entry) {
    if (*remaining<3) return false;
    size_t n=(size_t)(*p)[0]<<16 | (size_t)(*p)[1]<<8 | (*p)[2];
    *p+=3; *remaining-=3;
    if (!n || n>AETHER_X509_MAX_CERT || n>*remaining) return false;
    entry->p=*p; entry->n=n; *p+=n; *remaining-=n;
    return true;
}
void aether_x509_store_clear(struct aether_x509_store *store) {
    if (store) aether_crypto_clear(store,sizeof(*store));
}
bool aether_x509_store_init(struct aether_x509_store *store, const uint8_t *bundle,
                             size_t length, uint64_t utc) {
    if (!store) return false;
    aether_x509_store_clear(store);
    if (!bundle || length<8 || length>AETHER_X509_STORE_MAX || !utc ||
        bundle[0]!='A' || bundle[1]!='T' || bundle[2]!='B' || bundle[3]!='1' ||
        bundle[6] || bundle[7]) return false;
    unsigned count=(unsigned)bundle[4]<<8 | bundle[5];
    if (!count || count>AETHER_X509_ANCHORS_MAX) return false;
    const uint8_t *p=bundle+8;
    size_t remaining=length-8;
    struct bytes entry, empty={0,0};
    struct certificate root;
    for (unsigned i=0; i<count; ++i) {
        if (!store_entry(&p,&remaining,&entry) || !parse(entry,empty,&root) ||
            !authority(&root,0) || !equal(root.issuer,root.subject)) return false;
    }
    if (remaining) return false;
    store->bundle=bundle; store->length=length; store->utc=utc;
    return true;
}
bool aether_x509_store_chain(void *opaque, const char *hostname, const uint8_t *entries, size_t length) {
    struct aether_x509_store *store=opaque;
    if (!store) return false;
    aether_x509_auth_clear(&store->selected);
    if (!store->bundle || !entries) return false;
    const uint8_t *p=entries;
    size_t remaining=length;
    struct bytes last={0,0}, empty={0,0};
    unsigned count=0;
    while (remaining) {
        if (++count>AETHER_X509_MAX_CHAIN || !store_entry(&p,&remaining,&last) ||
            remaining<2 || p[0] || p[1]) return false;
        p+=2; remaining-=2;
    }
    struct certificate tail, root;
    if (!count || !parse(last,empty,&tail)) return false;
    p=store->bundle+8; remaining=store->length-8;
    unsigned anchors=(unsigned)store->bundle[4]<<8 | store->bundle[5];
    for (unsigned i=0; i<anchors; ++i) {
        struct bytes entry;
        if (!store_entry(&p,&remaining,&entry)) return false;
        if (!parse(entry,empty,&root) || !equal(tail.issuer,root.subject)) continue;
        if (aether_x509_auth_init(&store->selected,entry.p,entry.n,store->utc) &&
            aether_x509_chain(&store->selected,hostname,entries,length)) return true;
    }
    aether_x509_auth_clear(&store->selected);
    return false;
}
bool aether_x509_store_signature(void *opaque, uint16_t scheme, const uint8_t *data, size_t length,
                                  const uint8_t *signature, size_t signature_length) {
    struct aether_x509_store *store=opaque;
    return store && aether_x509_signature(&store->selected,scheme,data,length,signature,signature_length);
}
