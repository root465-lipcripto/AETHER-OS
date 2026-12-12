#ifndef AETHER_USERSPACE_WINDOW_PROTOCOL_H
#define AETHER_USERSPACE_WINDOW_PROTOCOL_H

#include <stdint.h>

#define AETHER_WINDOW_PROTOCOL_VERSION 1u
#define AETHER_WINDOW_MAX_COUNT 4u
#define AETHER_WINDOW_MAX_WIDTH 32u
#define AETHER_WINDOW_MAX_HEIGHT 32u
#define AETHER_WINDOW_OPEN 1u
#define AETHER_WINDOW_FILL_RECT 2u
#define AETHER_WINDOW_MOVE 3u
#define AETHER_WINDOW_CLOSE 4u

struct aether_window_request {
    uint32_t operation;
    uint32_t version;
    uint32_t window;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t color;
};

struct aether_window_reply {
    int64_t status;
    uint32_t window;
    uint32_t reserved;
    uint32_t version;
};

_Static_assert(sizeof(struct aether_window_request) == 32u,
               "window request wire size changed");
_Static_assert(sizeof(struct aether_window_reply) == 24u,
               "window reply wire size changed");

#endif
