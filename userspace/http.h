#ifndef AETHER_HTTP_H
#define AETHER_HTTP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_HTTP_LINE_MAX 1024u
#define AETHER_HTTP_HEADERS_MAX 8192u
#define AETHER_HTTP_REQUEST_MAX 1024u
#define AETHER_HTTP_LOCATION_MAX 256u

enum aether_http_parse_result {
    AETHER_HTTP_MORE, AETHER_HTTP_DONE, AETHER_HTTP_INVALID, AETHER_HTTP_LIMIT
};
/* Initialize before feeding. The caller owns the output buffer. */
struct aether_http_parser {
    uint8_t *body;
    size_t capacity, length, remaining, line_length, header_bytes;
    unsigned status, state, informational;
    bool has_length, chunked, saw_cr, location_present;
    char location[AETHER_HTTP_LOCATION_MAX];
    char line[AETHER_HTTP_LINE_MAX];
};
void aether_http_parser_init(struct aether_http_parser *p, uint8_t *body, size_t capacity);
enum aether_http_parse_result aether_http_feed(struct aether_http_parser *p,
    const uint8_t *data, size_t length, size_t *consumed);
/* Call when the TCP peer closes. An unfinished framed response is invalid. */
enum aether_http_parse_result aether_http_eof(struct aether_http_parser *p);
/* authority is the Host field, including a port when needed. target is an
   origin-form request target beginning with '/'. Returns zero on failure. */
size_t aether_http_get_request(const char *authority, const char *target,
                               uint8_t *out, size_t capacity);

enum aether_http_result {
    AETHER_HTTP_OK, AETHER_HTTP_BAD_ARGUMENT, AETHER_HTTP_TRANSPORT,
    AETHER_HTTP_TIMEOUT, AETHER_HTTP_BAD_RESPONSE, AETHER_HTTP_TOO_LARGE,
    AETHER_HTTP_BUSY, AETHER_HTTP_NO_ENTROPY, AETHER_HTTP_TLS, AETHER_HTTP_NO_TRUST
};
struct aether_http_response {
    unsigned status;
    size_t length;
    char location[AETHER_HTTP_LOCATION_MAX];
};
/* One HTTP/1.1 GET over IPv6 TCP. No redirects, TLS, or decompression.
   timeout is in AETHER_CLOCK_HZ ticks and covers the entire exchange. */
enum aether_http_result aether_http_get_ipv6(uint64_t service, const uint8_t address[16],
    uint16_t local_port, uint16_t remote_port, const char *authority, const char *target,
    uint64_t timeout, uint8_t *body, size_t capacity, struct aether_http_response *response);
/* HTTPS uses the provisioned AFS trust bundle and the system UTC clock.
   hostname is a DNS name used for SNI and certificate verification. */
enum aether_http_result aether_https_get_ipv6(uint64_t service, const uint8_t address[16],
    uint16_t local_port, uint16_t remote_port, const char *hostname, const char *authority,
    const char *target, uint64_t timeout, uint8_t *body, size_t capacity,
    struct aether_http_response *response);
#endif
