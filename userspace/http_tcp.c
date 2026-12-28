#include "http_transport.h"

enum aether_http_result aether_http_get_ipv6(uint64_t service, const uint8_t address[16],
    uint16_t local_port, uint16_t remote_port, const char *authority, const char *target,
    uint64_t timeout, uint8_t *body, size_t capacity, struct aether_http_response *response) {
    uint8_t request[AETHER_HTTP_REQUEST_MAX];
    if (!service || !address || !local_port || !remote_port || !timeout || !response ||
        (!body && capacity)) return AETHER_HTTP_BAD_ARGUMENT;
    *response=(struct aether_http_response){0};
    size_t length=aether_http_get_request(authority,target,request,sizeof(request));
    if (!length) return AETHER_HTTP_BAD_ARGUMENT;
    struct http_transport t={.service=service,.start=clock_ticks(),.timeout=timeout};
    enum aether_http_result status=open_transport(&t,address,local_port,remote_port);
    if (status!=AETHER_HTTP_OK) {
        if (t.pending || t.opened) finish(&t,false);
        return status;
    }
    status=AETHER_HTTP_TRANSPORT;
    if (!write_transport(&t,request,length)) { status=failure(&t); goto done; }
    struct aether_http_parser parser;
    aether_http_parser_init(&parser,body,capacity);
    for (;;) {
        uint8_t bytes[62]; size_t count;
        int read=read_transport(&t,bytes,sizeof(bytes),&count);
        enum aether_http_parse_result parsed;
        if (read==0) parsed=aether_http_eof(&parser);
        else if (read>0) parsed=aether_http_feed(&parser,bytes,count,0);
        else { status=failure(&t); goto done; }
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
done:
    finish(&t,status==AETHER_HTTP_OK);
    return status;
}
