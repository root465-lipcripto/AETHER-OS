#include "include/aether.h"
#include "include/router_protocol.h"
#include "http.h"

static uint8_t body[128];
static int fail(char code) {
    aether_write("AETHER HTTP CLIENT FAIL ", 24);
    aether_write(&code, 1);
    aether_write("\n", 1);
    return 1;
}
int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service, 8,
                     (uintptr_t)&sender) != 8) return fail('a');
    struct aether_route_query query = {.operation = AETHER_ROUTE_QUERY,
        .destination = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1}};
    struct aether_route_result route;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query) ||
            aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&route, sizeof(route),
                         (uintptr_t)&sender) != sizeof(route) || sender != service ||
            route.operation != AETHER_ROUTE_RESULT) return fail('b');
        if (route.status == AETHER_ROUTE_STATUS_OK) break;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 500);
    if (route.status != AETHER_ROUTE_STATUS_OK) return fail('c');
    struct aether_http_response response;
    enum aether_http_result r = aether_http_get_ipv6(service, query.destination, 40300, 8080,
        "example.test:8080", "/hello?q=1", 500, body, sizeof(body), &response);
    if (r != AETHER_HTTP_OK || response.status != 200 || response.length != 11) return fail((char)('0' + r));
    static const char expected[] = "hello world";
    for (unsigned i = 0; i < 11; ++i) if (body[i] != (uint8_t)expected[i]) return 1;
    r = aether_http_get_ipv6(service, query.destination, 40301, 8080,
        "example.test:8080", "/fixed", 500, body, sizeof(body), &response);
    if (r != AETHER_HTTP_OK || response.status != 201 || response.length != 4 ||
        body[0] != 'd' || body[3] != 'e') return fail('d');
    r = aether_http_get_ipv6(service, query.destination, 40302, 8080,
        "example.test:8080", "/invalid", 500, body, sizeof(body), &response);
    if (r != AETHER_HTTP_BAD_RESPONSE) return fail('e');
    r = aether_http_get_ipv6(service, query.destination, 40303, 8080,
        "example.test:8080", "/large", 500, body, 2, &response);
    if (r != AETHER_HTTP_TOO_LARGE) return fail((char)('0' + r));
    r = aether_http_get_ipv6(service, query.destination, 40304, 8080,
        "example.test:8080", "/timeout", 50, body, sizeof(body), &response);
    if (r != AETHER_HTTP_TIMEOUT) return fail('g');
    r = aether_http_get_ipv6(service, query.destination, 40305, 8080,
        "example.test:8080", "/after", 500, body, sizeof(body), &response);
    if (r != AETHER_HTTP_OK || response.status != 201 || response.length != 4) return fail('h');
    r = aether_http_get_ipv6(service, query.destination, 40306, 8080,
        "example.test:8080", "/close", 500, body, sizeof(body), &response);
    if (r != AETHER_HTTP_OK || response.status != 200 || response.length != 5 ||
        body[0] != 'c' || body[4] != 'e') return fail('i');
    aether_write("AETHER HTTP CLIENT PASS\n", 24);
    return 0;
}
