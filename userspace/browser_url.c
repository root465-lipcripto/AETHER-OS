#include "browser_url.h"
#include <stddef.h>

static size_t len(const char *s) { size_t n=0; while (s[n]) ++n; return n; }
static bool prefix(const char *s,const char *p) {
    size_t i=0; while (p[i] && s[i]==p[i]) ++i; return !p[i];
}
static int hex(char c) {
    return c>='0'&&c<='9' ? c-'0' : c>='a'&&c<='f' ? c-'a'+10 :
           c>='A'&&c<='F' ? c-'A'+10 : -1;
}
static bool ipv6(const char *s,size_t n,uint8_t out[16]) {
    uint16_t words[8]={0}; unsigned count=0; int gap=-1; size_t i=0;
    if (n>=2 && s[0]==':' && s[1]==':') { gap=0; i=2; }
    while (i<n) {
        if (count>=8) return false;
        unsigned value=0,digits=0;
        while (i<n && hex(s[i])>=0) {
            if (++digits>4) return false;
            value=(value<<4)|(unsigned)hex(s[i++]);
        }
        if (!digits) return false;
        words[count++]=(uint16_t)value;
        if (i==n) break;
        if (s[i++]!=':') return false;
        if (i<n && s[i]==':') {
            if (gap>=0) return false;
            gap=(int)count; ++i;
        } else if (i==n) return false;
    }
    if (gap<0 && count!=8) return false;
    if (gap>=0) {
        if (count>=8) return false;
        unsigned extra=8u-count;
        for (unsigned j=count; j>(unsigned)gap; --j) words[j+extra-1]=words[j-1];
        for (unsigned j=(unsigned)gap; j<(unsigned)gap+extra; ++j) words[j]=0;
    }
    for (unsigned j=0; j<8; ++j) { out[j*2]=(uint8_t)(words[j]>>8); out[j*2+1]=(uint8_t)words[j]; }
    return true;
}
static bool hostname(const char *s,size_t n) {
    if (!n || n>127) return false;
    size_t label=0;
    for (size_t i=0; i<n; ++i) {
        char c=s[i]; bool alnum=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
        if (c=='.') {
            if (!label || s[i-1]=='-') return false;
            label=0;
        } else {
            if ((!alnum && c!='-') || (!label && c=='-') || ++label>63) return false;
        }
    }
    return label && s[n-1]!='-';
}
bool aether_browser_http_url(const char *text,struct aether_browser_url *u) {
    if (!text || !u || (!prefix(text,"http://") && !prefix(text,"https://")) || len(text)>=AETHER_BROWSER_URL_MAX) return false;
    *u=(struct aether_browser_url){0}; u->secure=prefix(text,"https://"); u->port=u->secure ? 443 : 80;
    for (size_t i=0; text[i]; ++i) u->canonical[i]=text[i];
    const char *s=text+(u->secure ? 8 : 7),*a=s;
    while (*s && *s!='/' && *s!='?' && *s!='#') ++s;
    size_t auth=(size_t)(s-a);
    if (!auth || auth>=sizeof(u->authority)) return false;
    for (size_t j=0; j<auth; ++j) u->authority[j]=a[j];
    const char *port=0; size_t host_len;
    if (*a=='[') {
        size_t j=1; while (j<auth && a[j]!=']') ++j;
        if (u->secure || j==auth || j<=1 || !ipv6(a+1,j-1,u->address)) return false;
        u->literal=true; host_len=j-1;
        for (size_t k=0; k<host_len; ++k) u->host[k]=a[k+1];
        if (j+1<auth) { if (a[j+1]!=':') return false; port=a+j+2; }
    } else {
        host_len=0; while (host_len<auth && a[host_len]!=':') ++host_len;
        if (!hostname(a,host_len)) return false;
        for (size_t k=0; k<host_len; ++k) u->host[k]=a[k];
        if (host_len<auth) port=a+host_len+1;
    }
    if (host_len>=sizeof(u->host)) return false;
    if (port) {
        const char *end=a+auth; unsigned value=0;
        if (port==end) return false;
        while (port<end) {
            if (*port<'0' || *port>'9' || value>6553u) return false;
            value=value*10u+(unsigned)(*port++-'0');
        }
        if (!value || value>65535u) return false;
        u->port=(uint16_t)value;
    }
    size_t at=0;
    if (*s!='/') u->target[at++]='/';
    while (*s && *s!='#') {
        unsigned char c=(unsigned char)*s++;
        if (c<33 || c>126 || at+1>=sizeof(u->target)) return false;
        if (c=='%' && (hex(s[0])<0 || !s[0] || hex(s[1])<0)) return false;
        u->target[at++]=(char)c;
    }
    if (*s=='#') {
        ++s; at=0;
        while (*s) {
            unsigned char c=(unsigned char)*s++;
            if (c<33 || c>126 || at+1>=sizeof(u->fragment)) return false;
            u->fragment[at++]=(char)c;
        }
    }
    return true;
}
/* Resolve HTTP references, including relative paths and dot segments. */
bool aether_browser_http_resolve(const char *base,const char *ref,char out[AETHER_BROWSER_URL_MAX]) {
    struct aether_browser_url b,check;
    if (!base || !ref || !out || !aether_browser_http_url(base,&b)) return false;
    if (prefix(ref,"http://") || prefix(ref,"https://")) {
        if (!aether_browser_http_url(ref,&check)) return false;
        size_t n=len(ref); for (size_t i=0; i<=n; ++i) out[i]=ref[i]; return true;
    }
    if (prefix(ref,"//")) {
        if (len(ref)+(b.secure ? 6u : 5u)>=AETHER_BROWSER_URL_MAX) return false;
        const char *scheme=b.secure ? "https:" : "http:"; size_t i=0;
        while (scheme[i]) { out[i]=scheme[i]; ++i; }
        for (size_t j=0;;++j) { out[i+j]=ref[j]; if (!ref[j]) break; }
        return aether_browser_http_url(out,&check);
    }
    for (size_t i=0; ref[i] && ref[i]!='/' && ref[i]!='?' && ref[i]!='#'; ++i)
        if (ref[i]==':') return false;
    char path[AETHER_BROWSER_URL_MAX]; size_t n=0;
    if (*ref=='#') {
        while (b.target[n]) { path[n]=b.target[n]; ++n; }
    } else if (*ref=='?') {
        while (b.target[n] && b.target[n]!='?') { path[n]=b.target[n]; ++n; }
    } else if (*ref!='/') {
        size_t end=0;
        while (b.target[end] && b.target[end]!='?') { if (b.target[end]=='/') n=end+1; ++end; }
        for (size_t i=0; i<n; ++i) path[i]=b.target[i];
    }
    size_t i=0; while (ref[i]) {
        if (n+1>=sizeof(path)) return false;
        path[n++]=ref[i++];
    }
    path[n]=0;
    /* Normalize path segments without changing query or fragment. */
    char normalized[AETHER_BROWSER_URL_MAX]; size_t used=1, pos=0;
    normalized[0]='/';
    bool trailing=false;
    while (pos<n && path[pos]!='?' && path[pos]!='#') {
        if (path[pos]=='/') { ++pos; trailing=true; continue; }
        size_t part=pos;
        while (pos<n && path[pos]!='/' && path[pos]!='?' && path[pos]!='#') ++pos;
        size_t size=pos-part; trailing=false;
        if (size==1 && path[part]=='.') { trailing=true; continue; }
        if (size==2 && path[part]=='.' && path[part+1]=='.') {
            while (used>1 && normalized[used-1]!='/') --used;
            if (used>1) --used;
            trailing=true; continue;
        }
        if (used>1) normalized[used++]='/';
        for (size_t j=part; j<pos; ++j) normalized[used++]=path[j];
    }
    if (trailing && used>1) normalized[used++]='/';
    while (pos<n) normalized[used++]=path[pos++];
    if (used>=sizeof(normalized)) return false;
    normalized[used]=0;
    size_t at=0; const char *scheme=b.secure ? "https://" : "http://";
    while (scheme[at]) { out[at]=scheme[at]; ++at; }
    for (size_t j=0; b.authority[j]; ++j) {
        if (at+1>=AETHER_BROWSER_URL_MAX) return false;
        out[at++]=b.authority[j];
    }
    for (size_t j=0; j<used; ++j) {
        if (at+1>=AETHER_BROWSER_URL_MAX) return false;
        out[at++]=normalized[j];
    }
    out[at]=0; return aether_browser_http_url(out,&check);
}
static bool redirect_status(unsigned status) {
    return status==301 || status==302 || status==303 || status==307 || status==308;
}
static bool has_fragment(const char *reference) {
    for (size_t i=0; reference[i]; ++i) if (reference[i]=='#') return true;
    return false;
}
static bool inherit_fragment(char target[AETHER_BROWSER_URL_MAX],const char *fragment) {
    size_t size=len(target),part=len(fragment);
    if (!part) return true;
    if (size+part+2u>AETHER_BROWSER_URL_MAX) return false;
    target[size++]='#';
    for (size_t i=0; i<part; ++i) target[size++]=fragment[i];
    target[size]=0;
    return true;
}
bool aether_browser_http_redirect(unsigned status,const struct aether_browser_url *current,
                                  const char *location,unsigned followed,
                                  struct aether_browser_url *next) {
    if (!current || !location || !next || !redirect_status(status) ||
        followed>=AETHER_BROWSER_REDIRECT_MAX || !location[0]) return false;
    char target[AETHER_BROWSER_URL_MAX];
    if (!aether_browser_http_resolve(current->canonical,location,target)) return false;
    if (!has_fragment(location) && !inherit_fragment(target,current->fragment)) return false;
    return aether_browser_http_url(target,next);
}
