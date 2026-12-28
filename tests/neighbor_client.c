#include "include/aether.h"
#include "include/neighbor_protocol.h"
#include "include/router_protocol.h"

static int resolve(uint64_t service, struct aether_neighbor_request *request,
                   struct aether_neighbor_result *response) {
    int64_t result;
    do {
        result = aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(*request));
        if (result == -AETHER_EAGAIN) (void)aether_call0(AETHER_SYS_YIELD);
    } while (result == -AETHER_EAGAIN);
    if (result != sizeof(*request)) return 1;
    uint64_t sender = 0;
    result = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)response,
                          sizeof(*response), (uintptr_t)&sender);
    return result != sizeof(*response) || sender != service || response->operation != AETHER_NEIGHBOR_RESULT;
}

static void wait_ticks(uint64_t ticks) {
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < ticks)
        (void)aether_call0(AETHER_SYS_YIELD);
}

static int confirm(uint64_t service, const struct aether_neighbor_request *request, uint8_t status) {
    struct aether_neighbor_confirmation message = {.operation = AETHER_NEIGHBOR_CONFIRM};
    const uint8_t mac[6] = {2, 0, 0, 0, 0, status == AETHER_NEIGHBOR_OK ? 1 : 2};
    for (unsigned i = 0; i < 16; ++i) message.address[i] = request->address[i];
    for (unsigned i = 0; i < 6; ++i) message.mac[i] = mac[i];
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&message, sizeof(message)) != sizeof(message)) return 1;
    struct aether_neighbor_result result;
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result,
                     sizeof(result), (uintptr_t)&sender) != sizeof(result)) return 1;
    return sender != service || result.operation != AETHER_NEIGHBOR_RESULT || result.status != status;
}

static int check_router(uint64_t service, uint8_t kind) {
    struct aether_router_query query = {AETHER_ROUTER_QUERY, kind, 0};
    struct aether_router_result result;
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query)) return 1;
        uint64_t sender = 0;
        if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result,
                         sizeof(result), (uintptr_t)&sender) != sizeof(result) || sender != service ||
            result.operation != AETHER_ROUTER_RESULT) return 1;
        if (result.status == AETHER_ROUTER_OK) {
            if (result.mtu[2] != 5 || result.mtu[3] != 220) return 1;
            if (kind == AETHER_ROUTER_KIND_DEFAULT)
                return result.address[0] != 0xfe || result.address[15] != 1 || result.flags != 1;
            return result.prefix_length != 64 || result.flags != 3 || result.address[0] != 0x20 ||
                   result.address[1] != 1 || result.address[2] != 0x0d || result.address[3] != 0xb8;
        }
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started < 500);
    return 1;
}

static int check_address(uint64_t service, uint8_t index, uint8_t state) {
    struct aether_router_query query = {AETHER_ROUTER_QUERY, AETHER_ROUTER_KIND_ADDRESS, index};
    struct aether_router_result result;
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    do {
        uint64_t sender = 0;
        if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query) ||
            aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result,
                         sizeof(result), (uintptr_t)&sender) != sizeof(result) || sender != service ||
            result.operation != AETHER_ROUTER_RESULT) return 1;
        bool state_matches = result.flags == state ||
            (state == AETHER_ADDRESS_TENTATIVE && result.flags == AETHER_ADDRESS_PREFERRED);
        if (result.status == AETHER_ROUTER_OK && state_matches)
            return result.address[5] != index + 1;
        (void)aether_call0(AETHER_SYS_YIELD);
    } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 500);
    return 1;
}

static int check_route(uint64_t service, bool remote) {
    struct aether_route_query query = {.operation = AETHER_ROUTE_QUERY,
        .destination = {0x20, 1, 0x0d, 0xb8, 0, remote ? 9 : 1, [15] = 1}};
    struct aether_route_result result;
    uint64_t sender = 0;
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)&query, sizeof(query)) != sizeof(query) ||
        aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&result,
                     sizeof(result), (uintptr_t)&sender) != sizeof(result)) return 1;
    if (sender != service || result.operation != AETHER_ROUTE_RESULT || result.status != AETHER_ROUTE_STATUS_OK ||
        result.source[0] != 0x20 || result.source[5] != 1) return 1;
    return remote ? result.next_hop[0] != 0xfe || result.next_hop[15] != 1
                  : result.next_hop[0] != 0x20 || result.next_hop[5] != 1 || result.next_hop[15] != 1;
}

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service)) return 1;
    if (check_router(service, AETHER_ROUTER_KIND_DEFAULT) ||
        check_router(service, AETHER_ROUTER_KIND_PREFIX)) return 1;
    aether_write("AETHER NEIGHBOR ROUTERS PASS\n", sizeof("AETHER NEIGHBOR ROUTERS PASS\n") - 1u);
    if (check_address(service, 0, AETHER_ADDRESS_PREFERRED)) {
        aether_write("AETHER NEIGHBOR ADDRESS 0 FAIL\n", sizeof("AETHER NEIGHBOR ADDRESS 0 FAIL\n") - 1u);
        return 1;
    }
    if (check_address(service, 1, AETHER_ADDRESS_TENTATIVE)) {
        aether_write("AETHER NEIGHBOR ADDRESS 1 FAIL\n", sizeof("AETHER NEIGHBOR ADDRESS 1 FAIL\n") - 1u);
        return 1;
    }
    aether_write("AETHER NEIGHBOR ADDRESSES PASS\n", sizeof("AETHER NEIGHBOR ADDRESSES PASS\n") - 1u);
    if (check_route(service, false) || check_route(service, true)) {
        aether_write("AETHER NEIGHBOR ROUTE FAIL\n", sizeof("AETHER NEIGHBOR ROUTE FAIL\n") - 1u);
        return 1;
    }
    aether_write("AETHER NEIGHBOR ROUTES PASS\n", sizeof("AETHER NEIGHBOR ROUTES PASS\n") - 1u);
    struct aether_neighbor_request request = {.operation = AETHER_NEIGHBOR_RESOLVE,
                                             .address = {0xfe, 0x80, [15] = 1}};
    struct aether_neighbor_result response;
    const uint8_t expected[6] = {2, 0, 0, 0, 0, 1};
    for (unsigned n = 0; n < 2; ++n) {
        if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_OK) return 1;
        for (unsigned i = 0; i < 6; ++i) if (response.mac[i] != expected[i]) return 1;
    }
    if (confirm(service, &request, AETHER_NEIGHBOR_OK) ||
        confirm(service, &request, AETHER_NEIGHBOR_INVALID)) return 1;
    aether_write("AETHER NEIGHBOR LINK CACHE PASS\n", sizeof("AETHER NEIGHBOR LINK CACHE PASS\n") - 1u);
    request = (struct aether_neighbor_request){.operation = AETHER_NEIGHBOR_RESOLVE,
        .address = {0x20, 1, 0x0d, 0xb8, 0, 1, [15] = 1}};
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_OK) return 1;
    request = (struct aether_neighbor_request){.operation = AETHER_NEIGHBOR_RESOLVE,
                                             .address = {0xfe, 0x80, [15] = 1}};
    request.address[0] = 0xff;
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_INVALID) return 1;
    request.address[0] = 0xfe;
    request.address[15] = 2;
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_TIMEOUT) return 1;
    request.address[15] = 1;
    wait_ticks(31 * AETHER_CLOCK_HZ);
    if (check_address(service, 1, AETHER_ADDRESS_PREFERRED)) return 1;
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_OK) return 1;
    wait_ticks(7 * AETHER_CLOCK_HZ);
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_OK) return 1;
    for (unsigned i = 0; i < 6; ++i) if (response.mac[i] != expected[i]) return 1;
    aether_write("AETHER NEIGHBOR CLIENT PASS\n", 28);
    return 0;
}
