#include "browser_url.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    struct aether_browser_url u; char out[AETHER_BROWSER_URL_MAX];
    assert(aether_browser_http_url("http://[2001:db8::1]:8080/a?q=1#section",&u));
    assert(u.literal && u.port==8080 && u.address[0]==0x20 && u.address[15]==1);
    assert(!strcmp(u.target,"/a?q=1") && !strcmp(u.fragment,"section"));
    assert(aether_browser_http_url("http://example.test",&u) && !u.literal && u.port==80);
    assert(!strcmp(u.target,"/") && !strcmp(u.host,"example.test"));
    assert(aether_browser_http_url("http://[::]/",&u));
    assert(!aether_browser_http_url("http://[1::2::3]/",&u));
    assert(!aether_browser_http_url("http://[1:2:3]/",&u));
    assert(!aether_browser_http_url("http://user@example.test/",&u));
    assert(!aether_browser_http_url("http://example.test:65536/",&u));
    assert(!aether_browser_http_url("http://example.test/a%2",&u));
    assert(aether_browser_http_url("https://example.test/",&u) && u.secure && u.port==443);
    assert(!aether_browser_http_url("https://[::1]/",&u));
    assert(aether_browser_http_resolve("https://example.test/a/b","../next",out));
    assert(!strcmp(out,"https://example.test/next"));
    assert(aether_browser_http_resolve("https://example.test/a","//other.test/x",out));
    assert(!strcmp(out,"https://other.test/x"));
    assert(aether_browser_http_resolve("https://example.test/a","http://other.test/",out));
    assert(!strcmp(out,"http://other.test/"));
    assert(aether_browser_http_resolve("http://example.test/a/b?x=1","next#id",out));
    assert(!strcmp(out,"http://example.test/a/next#id"));
    assert(aether_browser_http_resolve("http://example.test/a/b?x=1","#id",out));
    assert(!strcmp(out,"http://example.test/a/b?x=1#id"));
    assert(aether_browser_http_resolve("http://example.test/a/b","../next",out));
    assert(!strcmp(out,"http://example.test/next"));
    assert(aether_browser_http_resolve("http://example.test/a/b","/x/./y/../z",out));
    assert(!strcmp(out,"http://example.test/x/z"));
    assert(!aether_browser_http_resolve("http://example.test/","javascript:alert(1)",out));
    puts("Browser URL tests passed");
}
