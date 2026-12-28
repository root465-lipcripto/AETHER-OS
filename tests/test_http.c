#include "http.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static enum aether_http_parse_result parse(const char *wire, size_t n, size_t step,
    uint8_t *body, size_t capacity, struct aether_http_parser *p) {
    aether_http_parser_init(p, body, capacity);
    enum aether_http_parse_result r = AETHER_HTTP_MORE;
    for (size_t at = 0; at < n && r == AETHER_HTTP_MORE;) {
        size_t count = n - at < step ? n - at : step, used = 0;
        r = aether_http_feed(p, (const uint8_t *)wire + at, count, &used);
        assert(used && used <= count);
        at += used;
    }
    return r;
}
static void good(const char *wire, const char *expected, unsigned status, bool close_delimited) {
    uint8_t body[128];
    struct aether_http_parser p;
    for (size_t step = 1; step <= strlen(wire); ++step) {
        enum aether_http_parse_result r = parse(wire, strlen(wire), step, body, sizeof(body), &p);
        if (close_delimited) {
            assert(r == AETHER_HTTP_MORE);
            r = aether_http_eof(&p);
        }
        assert(r == AETHER_HTTP_DONE && p.status == status && p.length == strlen(expected));
        assert(!memcmp(body, expected, p.length));
    }
}
static void bad(const char *wire) {
    uint8_t body[128]; struct aether_http_parser p;
    enum aether_http_parse_result r = parse(wire, strlen(wire), 1, body, sizeof(body), &p);
    if (r == AETHER_HTTP_MORE) r = aether_http_eof(&p);
    assert(r == AETHER_HTTP_INVALID);
}
int main(void) {
    good("HTTP/1.1 200 OK\r\nContent-Length: 5, 5\r\ncontent-length: 5\r\n\r\nhello", "hello", 200, false);
    good("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n"
         "3;name=\"a\\\"b\"\r\nabc\r\n2\r\nde\r\n0;end=yes\r\nX-Check: yes\r\n\r\n", "abcde", 200, false);
    good("HTTP/1.0 200 OK\r\n\r\nclose body", "close body", 200, true);
    good("HTTP/1.1 204 No Content\r\n\r\n", "", 204, false);
    good("HTTP/1.1 304 Not Modified\r\nContent-Length: 123\r\n\r\n", "", 304, false);
    uint8_t body[8]; struct aether_http_parser parser;
    const char redirect[]="HTTP/1.1 302 Found\r\nLocation:  ../next?q=1  \r\nContent-Length: 0\r\n\r\n";
    assert(parse(redirect,sizeof(redirect)-1,1,body,sizeof(body),&parser)==AETHER_HTTP_DONE &&
           parser.status==302 && parser.location_present && !strcmp(parser.location,"../next?q=1"));
    bad("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabc");
    bad("HTTP/1.1 200 OK\r\nContent-Length: 2, 3\r\n\r\nabc");
    bad("HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999999\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\n folded: bad\r\n\r\n");
    bad("HTTP/1.1 200 OK\n\n");
    bad("HTTP/1.1 101 Switching Protocols\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\naX\r\n0\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nContent-Length: 1\r\n\r\n");
    bad("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1;foo=\"unterminated\r\na\r\n");
    bad("HTTP/1.1 302 Found\r\nLocation: /one\r\nLocation: /two\r\nContent-Length: 0\r\n\r\n");
    uint8_t small_body[4], request[AETHER_HTTP_REQUEST_MAX]; struct aether_http_parser p;
    const char *large = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
    assert(parse(large, strlen(large), 2, small_body, sizeof(small_body), &p) == AETHER_HTTP_LIMIT);
    large = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello";
    assert(parse(large, strlen(large), 3, small_body, sizeof(small_body), &p) == AETHER_HTTP_LIMIT);
    large = "HTTP/1.0 200 OK\r\n\r\n12345";
    assert(parse(large, strlen(large), 1, small_body, sizeof(small_body), &p) == AETHER_HTTP_LIMIT);
    size_t n = aether_http_get_request("[2001:db8::1]:8080", "/a%20b?q=x", request, sizeof(request));
    const char *expected = "GET /a%20b?q=x HTTP/1.1\r\nHost: [2001:db8::1]:8080\r\nConnection: close\r\nAccept: */*\r\n\r\n";
    assert(n == strlen(expected) && !memcmp(request, expected, n));
    assert(!aether_http_get_request("example\r\nInjected: yes", "/", request, sizeof(request)));
    assert(!aether_http_get_request("example", "/bad\r\n", request, sizeof(request)));
    assert(!aether_http_get_request("example", "/bad%", request, sizeof(request)));
    assert(!aether_http_get_request("example", "/", request, 4));
    puts("HTTP request and streaming response parser tests passed");
    return 0;
}
