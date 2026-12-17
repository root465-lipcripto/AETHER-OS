#include "include/aether.h"
#include "include/neighbor_protocol.h"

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

int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service)) return 1;
    struct aether_neighbor_request request = {.operation = AETHER_NEIGHBOR_RESOLVE,
                                             .address = {0xfe, 0x80, [15] = 1}};
    struct aether_neighbor_result response;
    const uint8_t expected[6] = {2, 0, 0, 0, 0, 1};
    for (unsigned n = 0; n < 2; ++n) {
        if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_OK) return 1;
        for (unsigned i = 0; i < 6; ++i) if (response.mac[i] != expected[i]) return 1;
    }
    request.address[0] = 0xff;
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_INVALID) return 1;
    request.address[0] = 0xfe;
    request.address[15] = 2;
    if (resolve(service, &request, &response) || response.status != AETHER_NEIGHBOR_TIMEOUT) return 1;
    aether_write("AETHER NEIGHBOR CLIENT PASS\n", 28);
    return 0;
}
