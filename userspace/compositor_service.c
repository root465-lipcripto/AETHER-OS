#include "include/aether.h"
#include "include/window_protocol.h"

#define SCREEN_WIDTH 640u
#define SCREEN_HEIGHT 400u
#define REPAINT_CHUNK 128u
#define DESKTOP_COLOR UINT32_C(0xff0c131f)

struct user_window {
    uint64_t owner;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t pixels[AETHER_WINDOW_MAX_WIDTH * AETHER_WINDOW_MAX_HEIGHT];
    uint32_t active;
};

static struct user_window windows[AETHER_WINDOW_MAX_COUNT];
static uint32_t scanline[REPAINT_CHUNK];
static uint64_t surface_handle;

static int64_t send_reply(uint64_t receiver, int64_t status, uint32_t window) {
    struct aether_window_reply reply = {
        .status = status,
        .window = window,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
    };
    return aether_call3(AETHER_SYS_IPC_SEND, receiver,
                        (uintptr_t)&reply, sizeof(reply));
}

static uint32_t blend(uint32_t source, uint32_t destination) {
    uint32_t alpha = source >> 24;
    uint32_t inverse = 255u - alpha;
    uint32_t red = (((source >> 16) & 0xffu) * alpha +
                    ((destination >> 16) & 0xffu) * inverse + 127u) / 255u;
    uint32_t green = (((source >> 8) & 0xffu) * alpha +
                      ((destination >> 8) & 0xffu) * inverse + 127u) / 255u;
    uint32_t blue = ((source & 0xffu) * alpha +
                     (destination & 0xffu) * inverse + 127u) / 255u;
    return UINT32_C(0xff000000) | (red << 16) | (green << 8) | blue;
}

static bool repaint(int64_t left, int64_t top, int64_t right, int64_t bottom) {
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > SCREEN_WIDTH) right = SCREEN_WIDTH;
    if (bottom > SCREEN_HEIGHT) bottom = SCREEN_HEIGHT;
    if (left >= right || top >= bottom) return true;

    for (int64_t y = top; y < bottom; ++y) {
        for (int64_t chunk_x = left; chunk_x < right;) {
            uint32_t count = (uint32_t)(right - chunk_x);
            if (count > REPAINT_CHUNK) count = REPAINT_CHUNK;
            for (uint32_t column = 0; column < count; ++column) {
                int64_t x = chunk_x + column;
                uint32_t pixel = DESKTOP_COLOR;
                for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
                    const struct user_window *window = &windows[slot];
                    if (!window->active || x < window->x || y < window->y ||
                        x >= (int64_t)window->x + window->width ||
                        y >= (int64_t)window->y + window->height) continue;
                    size_t offset = (size_t)(y - window->y) * window->width +
                                    (size_t)(x - window->x);
                    pixel = blend(window->pixels[offset], pixel);
                }
                scanline[column] = pixel;
            }
            uint64_t byte_offset =
                ((uint64_t)y * SCREEN_WIDTH + (uint64_t)chunk_x) * sizeof(uint32_t);
            int64_t result = aether_call4(AETHER_SYS_SURFACE_UPDATE,
                surface_handle, byte_offset, (uintptr_t)scanline,
                (uint64_t)count * sizeof(uint32_t));
            if (result != (int64_t)count * (int64_t)sizeof(uint32_t)) return false;
            chunk_x += count;
        }
    }
    return aether_call3(AETHER_SYS_SURFACE_PRESENT, surface_handle, 0, 0) == 0;
}

static int64_t handle_request(uint64_t sender,
                              const struct aether_window_request *request,
                              uint32_t *window_result) {
    *window_result = 0;
    if (request->operation == AETHER_WINDOW_OPEN) {
        if (request->width == 0 || request->height == 0 ||
            request->width > AETHER_WINDOW_MAX_WIDTH ||
            request->height > AETHER_WINDOW_MAX_HEIGHT || request->x < 0 ||
            request->y < 0 || (uint64_t)(uint32_t)request->x + request->width >
            SCREEN_WIDTH || (uint64_t)(uint32_t)request->y + request->height >
            SCREEN_HEIGHT) return -(int64_t)AETHER_EINVAL;
        for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot)
            if (windows[slot].active && windows[slot].owner == sender)
                return -(int64_t)AETHER_EBUSY;
        for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
            struct user_window *window = &windows[slot];
            if (window->active) continue;
            window->owner = sender;
            window->x = request->x;
            window->y = request->y;
            window->width = request->width;
            window->height = request->height;
            window->active = 1;
            for (uint32_t i = 0; i < AETHER_WINDOW_MAX_WIDTH *
                                     AETHER_WINDOW_MAX_HEIGHT; ++i)
                window->pixels[i] = 0;
            if (!repaint(window->x, window->y,
                         (int64_t)window->x + window->width,
                         (int64_t)window->y + window->height)) {
                window->active = 0;
                return -5;
            }
            *window_result = slot;
            return 0;
        }
        return -(int64_t)AETHER_EAGAIN;
    }

    if (request->window >= AETHER_WINDOW_MAX_COUNT ||
        !windows[request->window].active ||
        windows[request->window].owner != sender)
        return -(int64_t)AETHER_EACCES;
    struct user_window *window = &windows[request->window];
    *window_result = request->window;

    if (request->operation == AETHER_WINDOW_FILL_RECT) {
        if (request->width == 0 || request->height == 0 || request->x < 0 ||
            request->y < 0 || (uint32_t)request->x > window->width ||
            (uint32_t)request->y > window->height ||
            request->width > window->width - (uint32_t)request->x ||
            request->height > window->height - (uint32_t)request->y)
            return -(int64_t)AETHER_EINVAL;
        for (uint32_t row = 0; row < request->height; ++row) {
            size_t start = (size_t)((uint32_t)request->y + row) * window->width +
                           (uint32_t)request->x;
            for (uint32_t column = 0; column < request->width; ++column)
                window->pixels[start + column] = request->color;
        }
        int64_t left = (int64_t)window->x + request->x;
        int64_t top = (int64_t)window->y + request->y;
        if (!repaint(left, top, left + request->width, top + request->height))
            return -5;
        return 0;
    }

    if (request->operation == AETHER_WINDOW_MOVE) {
        if (request->x < 0 || request->y < 0 ||
            (uint64_t)(uint32_t)request->x + window->width > SCREEN_WIDTH ||
            (uint64_t)(uint32_t)request->y + window->height > SCREEN_HEIGHT)
            return -(int64_t)AETHER_EINVAL;
        int32_t old_x = window->x;
        int32_t old_y = window->y;
        int64_t left = old_x < request->x ? old_x : request->x;
        int64_t top = old_y < request->y ? old_y : request->y;
        int64_t old_right = (int64_t)old_x + window->width;
        int64_t new_right = (int64_t)request->x + window->width;
        int64_t old_bottom = (int64_t)old_y + window->height;
        int64_t new_bottom = (int64_t)request->y + window->height;
        int64_t right = old_right > new_right ? old_right : new_right;
        int64_t bottom = old_bottom > new_bottom ? old_bottom : new_bottom;
        window->x = request->x;
        window->y = request->y;
        return repaint(left, top, right, bottom) ? 0 : -5;
    }

    if (request->operation == AETHER_WINDOW_CLOSE) {
        int32_t x = window->x;
        int32_t y = window->y;
        uint32_t width = window->width;
        uint32_t height = window->height;
        window->active = 0;
        window->owner = 0;
        return repaint(x, y, (int64_t)x + width, (int64_t)y + height) ? 0 : -5;
    }
    return -(int64_t)AETHER_EINVAL;
}

int64_t aether_main(void) {
    if (aether_call0(AETHER_SYS_ABI_VERSION) != 1) {
        aether_write("AETHER USER COMPOSITOR ABI MISMATCH\n",
                     sizeof("AETHER USER COMPOSITOR ABI MISMATCH\n") - 1u);
        return 1;
    }
    int64_t created = aether_call2(AETHER_SYS_SURFACE_CREATE,
                                   SCREEN_WIDTH, SCREEN_HEIGHT);
    if (created <= 0) {
        aether_write("AETHER USER COMPOSITOR SURFACE FAILED\n",
                     sizeof("AETHER USER COMPOSITOR SURFACE FAILED\n") - 1u);
        return 1;
    }
    surface_handle = (uint64_t)created;
    if (aether_call3(AETHER_SYS_SURFACE_PRESENT, surface_handle, 0, 0) != 0) {
        aether_write("AETHER USER COMPOSITOR PRESENT FAILED\n",
                     sizeof("AETHER USER COMPOSITOR PRESENT FAILED\n") - 1u);
        return 1;
    }
    aether_write("AETHER USER COMPOSITOR SERVICE READY\n",
                 sizeof("AETHER USER COMPOSITOR SERVICE READY\n") - 1u);

    uint8_t message[64];
    for (;;) {
        uint64_t sender = 0;
        int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
            (uintptr_t)message, sizeof(message), (uintptr_t)&sender);
        if (length < 0) continue;
        int64_t status = -(int64_t)AETHER_EINVAL;
        uint32_t window = 0;
        if ((size_t)length == sizeof(struct aether_window_request)) {
            const struct aether_window_request *request =
                (const struct aether_window_request *)message;
            if (request->version == AETHER_WINDOW_PROTOCOL_VERSION)
                status = handle_request(sender, request, &window);
        }
        (void)send_reply(sender, status, window);
    }
}
