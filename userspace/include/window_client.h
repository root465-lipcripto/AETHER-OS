#ifndef AETHER_USERSPACE_WINDOW_CLIENT_H
#define AETHER_USERSPACE_WINDOW_CLIENT_H

#include "aether.h"
#include "window_protocol.h"

#define AETHER_WINDOW_CLIENT_EVENT_CAPACITY 8u

struct aether_window_client {
    uint64_t compositor;
    struct aether_window_event events[AETHER_WINDOW_CLIENT_EVENT_CAPACITY];
    uint32_t event_head;
    uint32_t event_count;
};

union aether_window_client_message {
    uint8_t bytes[64];
    struct aether_window_reply reply;
    struct aether_window_event event;
};

static inline bool aether_window_client_event_type(uint32_t type) {
    return type == AETHER_WINDOW_EVENT_KEY ||
           type == AETHER_WINDOW_EVENT_MOUSE ||
           type == AETHER_WINDOW_EVENT_FOCUS ||
           type == AETHER_WINDOW_EVENT_RESIZE ||
           type == AETHER_WINDOW_EVENT_CLOSE_REQUEST;
}

static inline bool aether_window_client_queue_event(
    struct aether_window_client *client,
    const struct aether_window_event *event) {
    if (client->event_count == AETHER_WINDOW_CLIENT_EVENT_CAPACITY) return false;
    uint32_t index = (client->event_head + client->event_count) %
                     AETHER_WINDOW_CLIENT_EVENT_CAPACITY;
    client->events[index] = *event;
    ++client->event_count;
    return true;
}

/* Consume the 8-byte compositor task handle sent by init when launching a client. */
static inline bool aether_window_client_connect(
    struct aether_window_client *client) {
    if (client == 0) return false;
    client->compositor = 0;
    client->event_head = 0;
    client->event_count = 0;
    uint64_t sender = 0;
    int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)&client->compositor, sizeof(client->compositor),
        (uintptr_t)&sender);
    return length == (int64_t)sizeof(client->compositor) &&
           client->compositor != 0;
}

static inline bool aether_window_client_receive_reply(
    struct aether_window_client *client,
    struct aether_window_reply *reply) {
    for (;;) {
        union aether_window_client_message message;
        uint64_t sender = 0;
        int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
            (uintptr_t)message.bytes, sizeof(message.bytes), (uintptr_t)&sender);
        if (sender != client->compositor) return false;
        if (length == (int64_t)sizeof(message.reply) &&
            message.reply.type == AETHER_WINDOW_MESSAGE_REPLY &&
            message.reply.version == AETHER_WINDOW_PROTOCOL_VERSION) {
            *reply = message.reply;
            return true;
        }
        if (length == (int64_t)sizeof(message.event) &&
            message.event.version == AETHER_WINDOW_PROTOCOL_VERSION &&
            aether_window_client_event_type(message.event.type)) {
            if (!aether_window_client_queue_event(client, &message.event))
                return false;
            continue;
        }
        return false;
    }
}

/* Returns false for IPC/protocol errors; inspect reply->status for request errors. */
static inline bool aether_window_client_request(
    struct aether_window_client *client,
    const struct aether_window_request *request,
    struct aether_window_reply *reply) {
    if (client == 0 || request == 0 || reply == 0 || client->compositor == 0 ||
        request->version != AETHER_WINDOW_PROTOCOL_VERSION) return false;
    int64_t sent = aether_call3(AETHER_SYS_IPC_SEND_BLOCKING, client->compositor,
                                (uintptr_t)request, sizeof(*request));
    if (sent != (int64_t)sizeof(*request)) return false;
    return aether_window_client_receive_reply(client, reply);
}

static inline bool aether_window_client_bitmap(struct aether_window_client *client,
    const struct aether_window_bitmap *bitmap, struct aether_window_reply *reply) {
    if (!client || !bitmap || !reply || !client->compositor ||
        bitmap->request.operation != AETHER_WINDOW_BITMAP ||
        bitmap->request.version != AETHER_WINDOW_PROTOCOL_VERSION) return false;
    return aether_call3(AETHER_SYS_IPC_SEND_BLOCKING, client->compositor,
                        (uintptr_t)bitmap, sizeof(*bitmap)) == (int64_t)sizeof(*bitmap) &&
           aether_window_client_receive_reply(client, reply) && reply->status == 0;
}

static inline bool aether_window_client_text(struct aether_window_client *client,
    uint32_t window, int32_t x, int32_t y, const char *characters, uint32_t count,
    uint32_t scale, uint32_t color, struct aether_window_reply *reply) {
    struct aether_window_text text = {
        .request = {.operation = AETHER_WINDOW_TEXT, .version = AETHER_WINDOW_PROTOCOL_VERSION,
                    .window = window, .x = x, .y = y, .width = scale, .height = count,
                    .color = color}
    };
    if (!client || !characters || !reply || !count || count > AETHER_WINDOW_TEXT_CAPACITY)
        return false;
    for (uint32_t i = 0; i < count; ++i) text.characters[i] = characters[i];
    return aether_call3(AETHER_SYS_IPC_SEND_BLOCKING, client->compositor,
        (uintptr_t)&text, sizeof(text)) == (int64_t)sizeof(text) &&
        aether_window_client_receive_reply(client, reply) && reply->status == 0;
}

static inline bool aether_window_client_buffer_fill(
    struct aether_window_client *client, uint32_t window, int32_t x, int32_t y,
    uint32_t width, uint32_t height, uint32_t color, struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_BUFFER_FILL, .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window, .x = x, .y = y, .width = width, .height = height, .color = color
    };
    return aether_window_client_request(client, &request, reply) && reply->status == 0;
}

static inline bool aether_window_client_present(struct aether_window_client *client,
    uint32_t window, struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_PRESENT, .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window
    };
    return aether_window_client_request(client, &request, reply) && reply->status == 0;
}

/* Acknowledge a delivered resize after earlier drawing requests have completed. */
static inline bool aether_window_client_ack_event(
    struct aether_window_client *client, const struct aether_window_event *event) {
    if (event->type != AETHER_WINDOW_EVENT_RESIZE) return true;
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_ACK_RESIZE, .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = event->window, .width = event->code & 0xffffu, .height = event->code >> 16
    };
    struct aether_window_reply reply;
    return aether_window_client_request(client, &request, &reply) && reply.status == 0;
}

static inline bool aether_window_client_event(
    struct aether_window_client *client,
    struct aether_window_event *event) {
    if (client == 0 || event == 0 || client->compositor == 0) return false;
    if (client->event_count != 0) {
        *event = client->events[client->event_head];
        client->event_head = (client->event_head + 1u) %
                             AETHER_WINDOW_CLIENT_EVENT_CAPACITY;
        --client->event_count;
        return aether_window_client_ack_event(client, event);
    }
    union aether_window_client_message message;
    uint64_t sender = 0;
    int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)message.bytes, sizeof(message.bytes), (uintptr_t)&sender);
    if (sender != client->compositor ||
        length != (int64_t)sizeof(message.event) ||
        message.event.version != AETHER_WINDOW_PROTOCOL_VERSION ||
        !aether_window_client_event_type(message.event.type)) return false;
    *event = message.event;
    return aether_window_client_ack_event(client, event);
}

static inline bool aether_window_client_open(
    struct aether_window_client *client, int32_t x, int32_t y,
    uint32_t width, uint32_t height, uint32_t *window,
    struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_OPEN,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = UINT32_MAX,
        .x = x,
        .y = y,
        .width = width,
        .height = height,
    };
    if (!aether_window_client_request(client, &request, reply) ||
        reply->status != 0) return false;
    if (window != 0) *window = reply->window;
    return true;
}

/* Titles are short printable ASCII strings, owned by the window client. */
static inline bool aether_window_client_title(struct aether_window_client *client,
    uint32_t window, const char *title, struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_SET_TITLE, .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window
    };
    if (!title) return false;
    uint8_t *bytes = (uint8_t *)&request + offsetof(struct aether_window_request, x);
    for (unsigned i = 0; i < AETHER_WINDOW_TITLE_MAX && title[i]; ++i)
        bytes[i] = (uint8_t)title[i];
    return aether_window_client_request(client, &request, reply) && reply->status == 0;
}

static inline bool aether_window_client_fill(
    struct aether_window_client *client, uint32_t window, int32_t x, int32_t y,
    uint32_t width, uint32_t height, uint32_t color,
    struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_FILL_RECT,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window,
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .color = color,
    };
    return aether_window_client_request(client, &request, reply) &&
           reply->status == 0;
}

static inline bool aether_window_client_move(
    struct aether_window_client *client, uint32_t window, int32_t x, int32_t y,
    struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_MOVE,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window,
        .x = x,
        .y = y,
    };
    return aether_window_client_request(client, &request, reply) &&
           reply->status == 0;
}

static inline bool aether_window_client_resize(
    struct aether_window_client *client, uint32_t window,
    uint32_t width, uint32_t height, struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_RESIZE,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window,
        .width = width,
        .height = height,
    };
    return aether_window_client_request(client, &request, reply) &&
           reply->status == 0;
}

static inline bool aether_window_client_close(
    struct aether_window_client *client, uint32_t window,
    struct aether_window_reply *reply) {
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_CLOSE,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window,
    };
    return aether_window_client_request(client, &request, reply) &&
           reply->status == 0;
}

#endif
