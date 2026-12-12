#include "include/aether.h"
#include "include/window_protocol.h"

#define CLIENT_EVENT_CAPACITY 8u

union server_message {
    uint8_t bytes[64];
    struct aether_window_reply reply;
    struct aether_window_event event;
};

static uint64_t compositor_handle;
static struct aether_window_event pending_events[CLIENT_EVENT_CAPACITY];
static uint32_t pending_head;
static uint32_t pending_count;

static bool queue_event(const struct aether_window_event *event) {
    if (pending_count == CLIENT_EVENT_CAPACITY) return false;
    uint32_t index = (pending_head + pending_count) % CLIENT_EVENT_CAPACITY;
    pending_events[index] = *event;
    ++pending_count;
    return true;
}

static bool receive_reply(struct aether_window_reply *reply) {
    for (;;) {
        union server_message message;
        uint64_t sender = 0;
        int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
            (uintptr_t)message.bytes, sizeof(message.bytes), (uintptr_t)&sender);
        if (sender != compositor_handle) return false;
        if (length == (int64_t)sizeof(message.reply) &&
            message.reply.type == AETHER_WINDOW_MESSAGE_REPLY &&
            message.reply.version == AETHER_WINDOW_PROTOCOL_VERSION) {
            *reply = message.reply;
            return true;
        }
        if (length == (int64_t)sizeof(message.event) &&
            message.event.version == AETHER_WINDOW_PROTOCOL_VERSION &&
            (message.event.type == AETHER_WINDOW_EVENT_KEY ||
             message.event.type == AETHER_WINDOW_EVENT_MOUSE ||
             message.event.type == AETHER_WINDOW_EVENT_FOCUS)) {
            if (!queue_event(&message.event)) return false;
            continue;
        }
        return false;
    }
}

static bool send_request(struct aether_window_request *request,
                         struct aether_window_reply *reply) {
    if (aether_call3(AETHER_SYS_IPC_SEND, compositor_handle,
                     (uintptr_t)request, sizeof(*request)) !=
        (int64_t)sizeof(*request)) return false;
    return receive_reply(reply) && reply->status == 0;
}

static bool receive_event(struct aether_window_event *event) {
    if (pending_count != 0) {
        *event = pending_events[pending_head];
        pending_head = (pending_head + 1u) % CLIENT_EVENT_CAPACITY;
        --pending_count;
        return true;
    }
    union server_message message;
    uint64_t sender = 0;
    int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)message.bytes, sizeof(message.bytes), (uintptr_t)&sender);
    if (sender != compositor_handle || length != (int64_t)sizeof(message.event) ||
        message.event.version != AETHER_WINDOW_PROTOCOL_VERSION ||
        (message.event.type != AETHER_WINDOW_EVENT_KEY &&
         message.event.type != AETHER_WINDOW_EVENT_MOUSE &&
         message.event.type != AETHER_WINDOW_EVENT_FOCUS)) return false;
    *event = message.event;
    return true;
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
        .x = 500,
        .y = 200,
        .width = AETHER_WINDOW_MAX_WIDTH,
        .height = AETHER_WINDOW_MAX_HEIGHT,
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
    request.x = 320;
    request.y = 200;
    if (!send_request(&request, &reply)) return 4;

    request.operation = AETHER_WINDOW_FILL_RECT;
    request.x = 0;
    request.y = (int32_t)AETHER_WINDOW_MAX_HEIGHT - 1;
    request.width = 1;
    request.height = 1;
    request.color = UINT32_C(0xffffff00);
    if (!send_request(&request, &reply)) return 5;

    request.x = (int32_t)AETHER_WINDOW_MAX_WIDTH - 1;
    request.y = 0;
    request.color = UINT32_C(0xff00ffff);
    if (!send_request(&request, &reply)) return 6;

    request.x = (int32_t)AETHER_WINDOW_MAX_WIDTH - 8;
    request.y = (int32_t)AETHER_WINDOW_MAX_HEIGHT - 8;
    request.color = UINT32_C(0xffff5000);
    if (!send_request(&request, &reply)) return 7;

    aether_write("AETHER USER COMPOSITOR WINDOW READY\n",
                 sizeof("AETHER USER COMPOSITOR WINDOW READY\n") - 1u);

    bool mouse_move_received = false;
    bool mouse_click_received = false;
    bool key_received = false;
    bool invalid_resize_checked = false;
    bool resize_request_done = false;
    bool currently_focused = false;
    bool focus_lost_seen = false;
    bool focus_gain_announced = false;
    while (!mouse_move_received || !mouse_click_received || !key_received) {
        struct aether_window_event event;
        if (!receive_event(&event)) return 5;
        if (event.type == AETHER_WINDOW_EVENT_FOCUS &&
            event.code == AETHER_WINDOW_FOCUS_GAINED) {
            currently_focused = true;
            if (focus_lost_seen) {
                aether_write("AETHER USER WINDOW FOCUS GAINED\n",
                             sizeof("AETHER USER WINDOW FOCUS GAINED\n") - 1u);
                focus_gain_announced = true;
                focus_lost_seen = false;
            }
        }
        if (event.type == AETHER_WINDOW_EVENT_FOCUS &&
            event.code == AETHER_WINDOW_FOCUS_LOST) {
            currently_focused = false;
            focus_lost_seen = true;
            focus_gain_announced = false;
            aether_write("AETHER USER WINDOW FOCUS LOST\n",
                         sizeof("AETHER USER WINDOW FOCUS LOST\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_MOUSE && event.delta_x > 0) {
            mouse_move_received = true;
        }
        if (event.type == AETHER_WINDOW_EVENT_MOUSE && (event.buttons & 1u) != 0) {
            if (mouse_move_received) {
                aether_write("AETHER USER WINDOW MOUSE MOVE RECEIVED\n",
                             sizeof("AETHER USER WINDOW MOUSE MOVE RECEIVED\n") - 1u);
            }
            if (currently_focused && !focus_gain_announced) {
                aether_write("AETHER USER WINDOW FOCUS GAINED\n",
                             sizeof("AETHER USER WINDOW FOCUS GAINED\n") - 1u);
                focus_gain_announced = true;
            }
            mouse_click_received = true;
            aether_write("AETHER USER WINDOW MOUSE LEFT RECEIVED\n",
                         sizeof("AETHER USER WINDOW MOUSE LEFT RECEIVED\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'z') {
            if (invalid_resize_checked) continue;
            aether_write("AETHER USER WINDOW KEY z RECEIVED\n",
                         sizeof("AETHER USER WINDOW KEY z RECEIVED\n") - 1u);
            request.operation = AETHER_WINDOW_RESIZE;
            request.width = AETHER_WINDOW_MAX_WIDTH + 1u;
            request.height = 90;
            if (aether_call3(AETHER_SYS_IPC_SEND, compositor_handle,
                             (uintptr_t)&request, sizeof(request)) !=
                (int64_t)sizeof(request) || !receive_reply(&reply) ||
                reply.status != -(int64_t)AETHER_EINVAL) return 8;
            invalid_resize_checked = true;
            aether_write("AETHER USER WINDOW INVALID RESIZE REJECTED\n",
                         sizeof("AETHER USER WINDOW INVALID RESIZE REJECTED\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'x' &&
            invalid_resize_checked && !resize_request_done) {
            request.width = 90;
            request.height = 90;
            if (!send_request(&request, &reply)) return 9;
            resize_request_done = true;
            aether_write("AETHER USER WINDOW RESIZE REQUEST OK\n",
                         sizeof("AETHER USER WINDOW RESIZE REQUEST OK\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'q' &&
            resize_request_done) {
            key_received = true;
            aether_write("AETHER USER WINDOW CLIENT EXIT KEY RECEIVED\n",
                         sizeof("AETHER USER WINDOW CLIENT EXIT KEY RECEIVED\n") - 1u);
        }
    }
    return 0;
}
