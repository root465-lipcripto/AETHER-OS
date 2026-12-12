#include "include/aether.h"
#include "include/window_protocol.h"

static uint64_t compositor_handle;

static bool receive_reply(struct aether_window_reply *reply) {
    uint64_t sender = 0;
    int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)reply, sizeof(*reply), (uintptr_t)&sender);
    return length == (int64_t)sizeof(*reply) && sender == compositor_handle;
}

static bool send_request(struct aether_window_request *request,
                         struct aether_window_reply *reply) {
    if (aether_call3(AETHER_SYS_IPC_SEND, compositor_handle,
                     (uintptr_t)request, sizeof(*request)) !=
        (int64_t)sizeof(*request)) return false;
    return receive_reply(reply) && reply->version == AETHER_WINDOW_PROTOCOL_VERSION &&
           reply->status == 0;
}

int64_t aether_main(void) {
    uint64_t manager = 0;
    int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)&compositor_handle, sizeof(compositor_handle),
        (uintptr_t)&manager);
    if (length != (int64_t)sizeof(compositor_handle) || compositor_handle == 0)
        return 1;

    struct aether_window_request request = {
        .operation = AETHER_WINDOW_OPEN,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = UINT32_MAX,
        .x = 320,
        .y = 280,
        .width = 24,
        .height = 20,
    };
    struct aether_window_reply reply;
    if (!send_request(&request, &reply)) return 2;

    request.operation = AETHER_WINDOW_FILL_RECT;
    request.window = reply.window;
    request.x = 2;
    request.y = 3;
    request.width = 12;
    request.height = 8;
    request.color = UINT32_C(0xffff00ff);
    if (!send_request(&request, &reply)) return 3;

    request.operation = AETHER_WINDOW_MOVE;
    request.x = 336;
    request.y = 296;
    if (!send_request(&request, &reply)) return 4;

    aether_write("AETHER USER COMPOSITOR WINDOW READY\n",
                 sizeof("AETHER USER COMPOSITOR WINDOW READY\n") - 1u);
    return 0;
}
