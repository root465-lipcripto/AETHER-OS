#ifndef AETHER_USERSPACE_WINDOW_PROTOCOL_H
#define AETHER_USERSPACE_WINDOW_PROTOCOL_H

#include <stdint.h>

#define AETHER_WINDOW_PROTOCOL_VERSION 1u
#define AETHER_WINDOW_MAX_COUNT 4u
#define AETHER_WINDOW_MAX_WIDTH 120u
#define AETHER_WINDOW_MAX_HEIGHT 120u
#define AETHER_WINDOW_LARGE_WIDTH 480u
#define AETHER_WINDOW_LARGE_HEIGHT 300u
#define AETHER_WINDOW_MAXIMIZED_WIDTH 638u
#define AETHER_WINDOW_MAXIMIZED_HEIGHT 352u
#define AETHER_WINDOW_FRAME_BORDER 1u
#define AETHER_WINDOW_TITLEBAR_HEIGHT 16u
#define AETHER_WINDOW_OPEN 1u
#define AETHER_WINDOW_FILL_RECT 2u
#define AETHER_WINDOW_MOVE 3u
#define AETHER_WINDOW_CLOSE 4u
#define AETHER_WINDOW_RESIZE 5u
#define AETHER_WINDOW_SET_DESKTOP_CONFIG 6u
#define AETHER_WINDOW_BITMAP 7u
#define AETHER_WINDOW_PRESENT 8u
#define AETHER_WINDOW_BUFFER_FILL 9u
#define AETHER_WINDOW_SET_TITLE 10u
#define AETHER_WINDOW_ACK_RESIZE 11u
#define AETHER_WINDOW_TEXT 12u
#define AETHER_WINDOW_TEXT_CAPACITY 32u
#define AETHER_WINDOW_TITLE_MAX 12u
#define AETHER_WINDOW_BITMAP_SIDE 16u
#define AETHER_WINDOW_MESSAGE_REPLY 0x100u
#define AETHER_WINDOW_EVENT_KEY 0x201u
#define AETHER_WINDOW_EVENT_MOUSE 0x202u
#define AETHER_WINDOW_EVENT_FOCUS 0x203u
#define AETHER_WINDOW_EVENT_RESIZE 0x204u
#define AETHER_WINDOW_EVENT_CLOSE_REQUEST 0x205u
#define AETHER_WINDOW_FOCUS_LOST 0u
#define AETHER_WINDOW_FOCUS_GAINED 1u

struct aether_window_request {
    /* OPEN/RESIZE width/height describe client pixels; OPEN/MOVE x/y place the frame.
       FILL_RECT x/y are local to the client content area. */
    uint32_t operation;
    uint32_t version;
    uint32_t window;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t color;
};

/* One bit per pixel, most significant bit first within each row. */
/* Buffered text uses width as pixel scale and height as character count. */
struct aether_window_text {
    struct aether_window_request request;
    char characters[AETHER_WINDOW_TEXT_CAPACITY];
};
_Static_assert(sizeof(struct aether_window_text) == 64u, "text wire size changed");

struct aether_window_bitmap {
    struct aether_window_request request;
    uint16_t rows[AETHER_WINDOW_BITMAP_SIDE];
};
_Static_assert(sizeof(struct aether_window_bitmap) == 64u, "bitmap wire size changed");

struct aether_window_reply {
    uint32_t type;
    uint32_t version;
    int64_t status;
    uint32_t window;
    uint32_t reserved;
};

struct aether_window_event {
    uint32_t type;
    uint32_t version;
    uint32_t window; /* Service window slot. */
    uint32_t code;   /* ASCII for KEY, focus state for FOCUS, packed signed
                        client x/y (low/high 16 bits) for MOUSE, or width/height
                        (low/high 16 bits) for RESIZE. */
    int16_t delta_x; /* Relative movement for MOUSE. */
    int16_t delta_y;
    int32_t x;       /* Clamped service-surface pointer position. */
    int32_t y;
    uint8_t buttons; /* PS/2 left/right/middle and supported side-button bits. */
    int8_t wheel_delta; /* Positive is wheel-up for MOUSE events. */
    uint8_t reserved[2];
};

_Static_assert(sizeof(struct aether_window_request) == 32u,
               "window request wire size changed");
_Static_assert(sizeof(struct aether_window_reply) == 24u,
               "window reply wire size changed");
_Static_assert(sizeof(struct aether_window_event) == 32u,
               "window event wire size changed");

#endif
