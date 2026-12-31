#include "include/aether.h"
#include "include/window_protocol.h"
#include "include/desktop_settings.h"
#include "include/desktop_icons.h"
#include "include/desktop_wallpaper.h"
#include "include/desktop_taskbar.h"
#include "include/input_keys.h"

#define SCREEN_WIDTH 640u
#define SCREEN_HEIGHT 400u
_Static_assert(AETHER_WINDOW_MAXIMIZED_WIDTH + 2u * AETHER_WINDOW_FRAME_BORDER == SCREEN_WIDTH,
               "maximized window must span the desktop");
_Static_assert(AETHER_WINDOW_MAXIMIZED_HEIGHT + AETHER_WINDOW_TITLEBAR_HEIGHT +
               2u * AETHER_WINDOW_FRAME_BORDER == AETHER_BAR_TOP,
               "maximized window must leave the taskbar visible");
#define REPAINT_CHUNK SCREEN_WIDTH
#define EVENT_QUEUE_CAPACITY 16u
#define DAMAGE_REGION_CAPACITY 8u
#define CURSOR_WIDTH 8u
#define CURSOR_HEIGHT 10u
#define RESIZE_GRIP_SIZE 8u
#define MIN_WINDOW_WIDTH 16u
#define MIN_WINDOW_HEIGHT 16u
#define NO_WINDOW UINT32_MAX
#ifndef AETHER_DAMAGE_MERGE_EXTRA_PERCENT
#define AETHER_DAMAGE_MERGE_EXTRA_PERCENT 0u
#endif
#ifndef AETHER_COMPOSITOR_PROFILE
#define AETHER_COMPOSITOR_PROFILE 0
#endif

#if AETHER_COMPOSITOR_PROFILE
static uint64_t profile_clock(void) {
    uint32_t low, high;
    __asm__ volatile("lfence; rdtsc; lfence" : "=a"(low), "=d"(high) :: "memory");
    return ((uint64_t)high << 32) | low;
}

static char *profile_number(char *out, uint64_t value) {
    char digits[20];
    unsigned count = 0;
    do {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (count) *out++ = digits[--count];
    return out;
}

static void profile_repaint(uint64_t pixels, uint64_t cycles, size_t regions) {
    char line[96];
    char *out = line;
    const char *prefix = "AETHER REPAINT PROFILE ";
    while (*prefix) *out++ = *prefix++;
    out = profile_number(out, pixels);
    *out++ = ' ';
    out = profile_number(out, cycles);
    *out++ = ' ';
    out = profile_number(out, regions);
    *out++ = '\n';
    aether_write(line, (size_t)(out - line));
}
#endif

struct user_window {
    uint64_t owner;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t *pixels;
    uint32_t *large_pixels;
    uint32_t *maximized_pixels;
    int32_t saved_x, saved_y;
    uint32_t saved_width, saved_height;
    bool bitmap_dirty;
    uint64_t z_order;
    bool focused;
    bool minimized;
    bool close_requested;
    bool resize_dirty;
    bool stale_maximized;
    bool focus_dirty;
    uint32_t active;
    char title[AETHER_WINDOW_TITLE_MAX + 1u];
};

struct pending_event {
    uint64_t receiver;
    struct aether_window_event event;
};

struct repaint_rect {
    int64_t left;
    int64_t top;
    int64_t right;
    int64_t bottom;
};

static struct user_window windows[AETHER_WINDOW_MAX_COUNT];
static uint32_t scanline[REPAINT_CHUNK];
static struct pending_event event_queue[EVENT_QUEUE_CAPACITY];
static uint64_t surface_handle;
static uint64_t controller, settings_task;
static int pending_launch = -1;
static struct aether_desktop_config desktop_config = {0, true};
static int hovered_icon = -1;
static unsigned icon_phase;
static uint64_t hover_started;
static bool menu_open, bar_capture, bar_dirty;
static int menu_hover = -1;
static int menu_selected = -1;
static char menu_query[16];
static char bar_clock[12] = "----- --:--";
static uint64_t clock_second = UINT64_MAX;
static uint64_t next_z_order;
static uint32_t focused_window = NO_WINDOW;
static uint32_t event_head;
static uint32_t event_count;
static int32_t pointer_x = (int32_t)(SCREEN_WIDTH / 2u);
static int32_t pointer_y = (int32_t)(SCREEN_HEIGHT / 2u);
static uint8_t pointer_buttons;
static uint32_t drag_window = NO_WINDOW;
static uint32_t resize_window = NO_WINDOW;
static const char cursor_shape[CURSOR_HEIGHT][CURSOR_WIDTH + 1u] = {
    "#.......", "##......", "#+#.....", "#++#....", "#+++#...",
    "#++++#..", "#+++++#.", "#++++++#", "#+++##..", "#++#.#..",
};
static uint32_t frame_width(const struct user_window *window) {
    return window->width + 2u * AETHER_WINDOW_FRAME_BORDER;
}

static uint32_t frame_height(const struct user_window *window) {
    return window->height + AETHER_WINDOW_TITLEBAR_HEIGHT +
           2u * AETHER_WINDOW_FRAME_BORDER;
}

static uint32_t window_stride(const struct user_window *window) {
    return window->maximized_pixels ? AETHER_WINDOW_MAXIMIZED_WIDTH :
           window->large_pixels ? AETHER_WINDOW_LARGE_WIDTH : AETHER_WINDOW_MAX_WIDTH;
}

static uint32_t *window_pixels(struct user_window *window) {
    return window->maximized_pixels ? window->maximized_pixels :
           window->large_pixels ? window->large_pixels : window->pixels;
}

static const uint32_t *window_pixels_read(const struct user_window *window) {
    return window->maximized_pixels ? window->maximized_pixels :
           window->large_pixels ? window->large_pixels : window->pixels;
}

static void release_window_pixels(struct user_window *window) {
    if (window->maximized_pixels) {
        (void)aether_memory_unmap(window->maximized_pixels);
        window->maximized_pixels = 0;
    }
    if (window->large_pixels) {
        (void)aether_memory_unmap(window->large_pixels);
        window->large_pixels = 0;
    }
    if (window->pixels) {
        (void)aether_memory_unmap(window->pixels);
        window->pixels = 0;
    }
    window->bitmap_dirty = false;
}

static bool in_titlebar(const struct user_window *window, int32_t x, int32_t y) {
    return x >= window->x && x < window->x + (int32_t)frame_width(window) &&
           y > window->y &&
           y < window->y + (int32_t)AETHER_WINDOW_TITLEBAR_HEIGHT +
               (int32_t)AETHER_WINDOW_FRAME_BORDER;
}

static bool in_resize_grip(const struct user_window *window,
                           int32_t x, int32_t y) {
    return !window->maximized_pixels && x >= window->x + (int32_t)frame_width(window) -
                     (int32_t)RESIZE_GRIP_SIZE &&
           x < window->x + (int32_t)frame_width(window) &&
           y >= window->y + (int32_t)frame_height(window) -
                     (int32_t)RESIZE_GRIP_SIZE &&
           y < window->y + (int32_t)frame_height(window);
}

static void resize_pixels(struct user_window *window,
                          uint32_t width, uint32_t height) {
    uint32_t old_width = window->width;
    uint32_t old_height = window->height;
    uint32_t *pixels = window_pixels(window);
    uint32_t stride = window_stride(window);
    for (uint32_t y = 0; y < old_height; ++y)
        for (uint32_t x = 0; x < old_width; ++x)
            if (x >= width || y >= height) pixels[(size_t)y * stride + x] = 0;
    window->width = width;
    window->height = height;
}

static int64_t send_reply(uint64_t receiver, int64_t status, uint32_t window) {
    struct aether_window_reply reply = {
        .type = AETHER_WINDOW_MESSAGE_REPLY,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .status = status,
        .window = window,
    };
    return aether_call3(AETHER_SYS_IPC_SEND, receiver,
                        (uintptr_t)&reply, sizeof(reply));
}

static bool repaint_regions(const struct repaint_rect *regions, size_t count);

static bool repaint(int64_t left, int64_t top, int64_t right, int64_t bottom) {
    const struct repaint_rect region = {left, top, right, bottom};
    return repaint_regions(&region, 1);
}

static void set_focus(uint32_t slot) {
    if (focused_window == slot) return;
    if (focused_window < AETHER_WINDOW_MAX_COUNT &&
        windows[focused_window].active) {
        windows[focused_window].focused = false;
        windows[focused_window].focus_dirty = true;
    }
    focused_window = slot;
    bar_dirty = true;
    if (focused_window < AETHER_WINDOW_MAX_COUNT &&
        windows[focused_window].active) {
        windows[focused_window].focused = true;
        windows[focused_window].focus_dirty = true;
    }
}

static int hit_test(int32_t x, int32_t y) {
    int found = -1;
    uint64_t highest = 0;
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        const struct user_window *window = &windows[slot];
        if (!window->active || window->minimized || x < window->x || y < window->y ||
            x >= window->x + (int32_t)frame_width(window) ||
            y >= window->y + (int32_t)frame_height(window)) continue;
        if (found < 0 || window->z_order > highest) {
            found = (int)slot;
            highest = window->z_order;
        }
    }
    return found;
}

static uint32_t topmost_window(void) {
    uint32_t found = NO_WINDOW;
    uint64_t highest = 0;
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        if (windows[slot].active && !windows[slot].minimized &&
            (found == NO_WINDOW || windows[slot].z_order > highest)) {
            found = slot;
            highest = windows[slot].z_order;
        }
    }
    return found;
}

/* The title-bar control is omitted on very narrow client windows. */
static bool in_close_button(const struct user_window *window, int32_t x, int32_t y) {
    return window->width >= 48u && in_titlebar(window, x, y) &&
           x >= window->x + (int32_t)frame_width(window) - 16 &&
           x < window->x + (int32_t)frame_width(window) - 1;
}

static bool in_minimize_button(const struct user_window *window, int32_t x, int32_t y) {
    int32_t right = window->x + (int32_t)frame_width(window);
    int32_t inset = window->width >= 48u ? 32 : 16;
    return window->width >= 32u && in_titlebar(window, x, y) &&
           x >= right - inset && x < right - inset + 15;
}

static bool in_maximize_button(const struct user_window *window, int32_t x, int32_t y) {
    int32_t right = window->x + (int32_t)frame_width(window);
    return window->width >= 64u && in_titlebar(window, x, y) &&
           x >= right - 48 && x < right - 33;
}

static struct repaint_rect window_damage(const struct user_window *window) {
    return (struct repaint_rect){window->x, window->y,
        (int64_t)window->x + frame_width(window),
        (int64_t)window->y + frame_height(window)};
}

static void minimize_window(uint32_t slot) {
    struct user_window *window = &windows[slot];
    if (!window->active || window->minimized) return;
    window->minimized = true;
    bar_dirty = true;
    if (drag_window == slot) drag_window = NO_WINDOW;
    if (resize_window == slot) resize_window = NO_WINDOW;
    struct repaint_rect damage[2] = {window_damage(window)};
    size_t count = 1;
    if (focused_window == slot) {
        set_focus(topmost_window());
        if (focused_window < AETHER_WINDOW_MAX_COUNT)
            damage[count++] = window_damage(&windows[focused_window]);
    }
    (void)repaint_regions(damage, count);
}

static void activate_window(uint32_t slot) {
    struct user_window *window = &windows[slot];
    if (!window->active) return;
    uint32_t previous = focused_window;
    window->minimized = false;
    window->z_order = ++next_z_order;
    set_focus(slot);
    bar_dirty = true;
    struct repaint_rect damage[2] = {window_damage(window)};
    size_t count = 1;
    if (previous < AETHER_WINDOW_MAX_COUNT && previous != slot && windows[previous].active)
        damage[count++] = window_damage(&windows[previous]);
    (void)repaint_regions(damage, count);
}

/* Keep the original allocation while maximized so restoration cannot fail. */
static bool toggle_maximize(uint32_t slot) {
    struct user_window *window = &windows[slot];
    struct repaint_rect old = window_damage(window);
    if (!window->maximized_pixels) {
        size_t bytes = (size_t)AETHER_WINDOW_MAXIMIZED_WIDTH *
                       AETHER_WINDOW_MAXIMIZED_HEIGHT * sizeof(uint32_t);
        uint32_t *pixels = aether_memory_map((bytes + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
        if (!pixels) return false;
        uint32_t stride = window_stride(window);
        const uint32_t *source = window_pixels_read(window);
        for (uint32_t y = 0; y < AETHER_WINDOW_MAXIMIZED_HEIGHT; ++y)
            for (uint32_t x = 0; x < AETHER_WINDOW_MAXIMIZED_WIDTH; ++x)
                pixels[(size_t)y * AETHER_WINDOW_MAXIMIZED_WIDTH + x] =
                    y < window->height && x < window->width ? source[(size_t)y * stride + x] : 0;
        window->saved_x = window->x;
        window->saved_y = window->y;
        window->saved_width = window->width;
        window->saved_height = window->height;
        window->maximized_pixels = pixels;
        window->stale_maximized = false;
        window->x = 0;
        window->y = 0;
        window->width = AETHER_WINDOW_MAXIMIZED_WIDTH;
        window->height = AETHER_WINDOW_MAXIMIZED_HEIGHT;
    } else {
        uint32_t *destination = window->large_pixels ? window->large_pixels : window->pixels;
        uint32_t stride = window->large_pixels ? AETHER_WINDOW_LARGE_WIDTH : AETHER_WINDOW_MAX_WIDTH;
        for (uint32_t y = 0; y < window->saved_height; ++y)
            for (uint32_t x = 0; x < window->saved_width; ++x)
                destination[(size_t)y * stride + x] =
                    window->maximized_pixels[(size_t)y * AETHER_WINDOW_MAXIMIZED_WIDTH + x];
        (void)aether_memory_unmap(window->maximized_pixels);
        window->maximized_pixels = 0;
        window->x = window->saved_x;
        window->y = window->saved_y;
        window->width = window->saved_width;
        window->height = window->saved_height;
        window->stale_maximized = true;
    }
    window->bitmap_dirty = false;
    window->resize_dirty = true;
    const struct repaint_rect damage[] = {old, window_damage(window)};
    (void)repaint_regions(damage, sizeof(damage) / sizeof(damage[0]));
    return true;
}

static bool queue_event(uint64_t receiver,
                        const struct aether_window_event *event) {
    if (event_count == EVENT_QUEUE_CAPACITY) return false;
    uint32_t index = (event_head + event_count) % EVENT_QUEUE_CAPACITY;
    event_queue[index].receiver = receiver;
    event_queue[index].event = *event;
    ++event_count;
    return true;
}

static void close_owner_windows(uint64_t owner) {
    bool lost_focus = false;
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        struct user_window *window = &windows[slot];
        if (!window->active || window->owner != owner) continue;
        int32_t x = window->x;
        int32_t y = window->y;
        uint32_t width = window->width;
        uint32_t height = window->height;
        if (drag_window == slot) drag_window = NO_WINDOW;
        if (resize_window == slot) resize_window = NO_WINDOW;
        window->active = 0;
        bar_dirty = true;
        release_window_pixels(window);
        window->owner = 0;
        window->z_order = 0;
        if (focused_window == slot) lost_focus = true;
        window->focused = false;
        window->focus_dirty = false;
        (void)repaint(x, y, (int64_t)x + width +
                      2u * AETHER_WINDOW_FRAME_BORDER,
                      (int64_t)y + height + AETHER_WINDOW_TITLEBAR_HEIGHT +
                      2u * AETHER_WINDOW_FRAME_BORDER);
    }
    if (lost_focus) {
        set_focus(topmost_window());
        if (focused_window < AETHER_WINDOW_MAX_COUNT && windows[focused_window].active) {
            struct user_window *window = &windows[focused_window];
            (void)repaint(window->x, window->y,
                (int64_t)window->x + frame_width(window),
                (int64_t)window->y + frame_height(window));
        }
    }
}

static void close_exited_clients(void) {
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        const struct user_window *window = &windows[slot];
        if (!window->active) continue;
        uint64_t owner = window->owner;
        if (aether_call1(AETHER_SYS_IPC_PEER_ALIVE, owner) ==
            -(int64_t)AETHER_EBADF) {
            close_owner_windows(owner);
        }
    }
}

static void flush_events(void) {
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        struct user_window *window = &windows[slot];
        if (!window->active) continue;
        if (window->close_requested) {
            struct aether_window_event close = {
                .type = AETHER_WINDOW_EVENT_CLOSE_REQUEST,
                .version = AETHER_WINDOW_PROTOCOL_VERSION,
                .window = slot,
            };
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, window->owner,
                (uintptr_t)&close, sizeof(close));
            if (sent == (int64_t)sizeof(close)) window->close_requested = false;
            else if (sent == -(int64_t)AETHER_EAGAIN) return;
            else { close_owner_windows(window->owner); return; }
        }
        if (window->resize_dirty) {
            struct aether_window_event resized = {
                .type = AETHER_WINDOW_EVENT_RESIZE, .version = AETHER_WINDOW_PROTOCOL_VERSION,
                .window = slot, .code = window->width | (window->height << 16)
            };
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, window->owner,
                (uintptr_t)&resized, sizeof(resized));
            if (sent == (int64_t)sizeof(resized)) window->resize_dirty = false;
            else if (sent == -(int64_t)AETHER_EAGAIN) return;
            else { close_owner_windows(window->owner); return; }
        }
        if (!window->focus_dirty) continue;
        struct aether_window_event event = {
            .type = AETHER_WINDOW_EVENT_FOCUS,
            .version = AETHER_WINDOW_PROTOCOL_VERSION,
            .window = slot,
            .code = window->focused ? AETHER_WINDOW_FOCUS_GAINED :
                                     AETHER_WINDOW_FOCUS_LOST,
            .x = pointer_x,
            .y = pointer_y,
        };
        int64_t result = aether_call3(AETHER_SYS_IPC_SEND, window->owner,
            (uintptr_t)&event, sizeof(event));
        if (result == (int64_t)sizeof(event)) {
            window->focus_dirty = false;
        } else if (result == -(int64_t)AETHER_EAGAIN) {
            return;
        } else {
            close_owner_windows(window->owner);
            return;
        }
    }
    while (event_count != 0) {
        struct pending_event *pending = &event_queue[event_head];
        int64_t result = aether_call3(AETHER_SYS_IPC_SEND, pending->receiver,
            (uintptr_t)&pending->event, sizeof(pending->event));
        if (result == (int64_t)sizeof(pending->event)) {
            event_head = (event_head + 1u) % EVENT_QUEUE_CAPACITY;
            --event_count;
        } else if (result == -(int64_t)AETHER_EAGAIN) {
            return;
        } else {
            uint64_t receiver = pending->receiver;
            event_head = (event_head + 1u) % EVENT_QUEUE_CAPACITY;
            --event_count;
            close_owner_windows(receiver);
        }
    }
}

static void deliver_key(uint8_t key) {
    if (key == 27u && menu_open) {
        menu_open = false;
        menu_hover = -1;
        menu_selected = -1;
        menu_query[0] = '\0';
        bar_dirty = true;
        return;
    }
    if (key >= AETHER_KEY_F1 && key <= AETHER_KEY_F6) {
        if (menu_open) { menu_open = false; bar_dirty = true; }
        if (controller && pending_launch < 0)
            pending_launch = (int)(key - AETHER_KEY_F1);
        return;
    }
    if (menu_open) {
        if (key == '\n' || key == '\r') {
            int app = menu_selected >= 0 ? menu_selected :
                      aether_menu_app_for_row(0, menu_query);
            if (app >= 0 && controller && pending_launch < 0) pending_launch = app;
            menu_open = false;
            menu_hover = menu_selected = -1;
            menu_query[0] = '\0';
            bar_dirty = true;
            return;
        }
        if (key == 8u || key == 127u) {
            size_t length = 0;
            while (menu_query[length]) ++length;
            if (length != 0) menu_query[length - 1u] = '\0';
            menu_selected = aether_menu_app_for_row(0, menu_query);
            bar_dirty = true;
            return;
        }
        if (key == AETHER_KEY_UP || key == AETHER_KEY_DOWN) {
            menu_selected = aether_menu_move_selection(menu_selected,
                key == AETHER_KEY_DOWN ? 1 : -1, menu_query);
            bar_dirty = true;
            return;
        }
        if (key >= 0x20u && key <= 0x7eu) {
            size_t length = 0;
            while (menu_query[length]) ++length;
            if (length + 1u < sizeof(menu_query)) {
                menu_query[length] = (char)key;
                menu_query[length + 1u] = '\0';
                menu_selected = aether_menu_app_for_row(0, menu_query);
                bar_dirty = true;
            }
            return;
        }
        return;
    }
    if (focused_window >= AETHER_WINDOW_MAX_COUNT ||
        !windows[focused_window].active) return;
    struct aether_window_event event = {
        .type = AETHER_WINDOW_EVENT_KEY,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = focused_window,
        .code = key,
        .x = pointer_x,
        .y = pointer_y,
    };
    (void)queue_event(windows[focused_window].owner, &event);
}

static void deliver_mouse(const struct aether_mouse_event *mouse) {
    struct repaint_rect damage[6];
    size_t damage_count = 0;
    int32_t old_x = pointer_x;
    int32_t old_y = pointer_y;
    pointer_x += mouse->delta_x;
    pointer_y += mouse->delta_y;
    if (pointer_x < 0) pointer_x = 0;
    if (pointer_y < 0) pointer_y = 0;
    if (pointer_x >= (int32_t)SCREEN_WIDTH) pointer_x = (int32_t)SCREEN_WIDTH - 1;
    if (pointer_y >= (int32_t)SCREEN_HEIGHT) pointer_y = (int32_t)SCREEN_HEIGHT - 1;

    int target = hit_test(pointer_x, pointer_y);
    bool left_pressed = (mouse->buttons & 1u) != 0 &&
                        (pointer_buttons & 1u) == 0;
    bool left_released = (mouse->buttons & 1u) == 0 &&
                         (pointer_buttons & 1u) != 0;
    pointer_buttons = mouse->buttons;
    bool over_bar = pointer_y >= AETHER_BAR_TOP;
    bool over_menu = menu_open && aether_menu_contains(pointer_x, pointer_y);
    if (!over_menu && menu_hover >= 0) {
        menu_hover = -1;
        bar_dirty = true;
    }
    if (bar_capture || (drag_window == NO_WINDOW && resize_window == NO_WINDOW &&
        (over_bar || over_menu || (menu_open && left_pressed)))) {
        int app = over_menu ? aether_menu_app_at_query(pointer_x, pointer_y,
                                                        menu_query) : -1;
        if (menu_hover != app) { menu_hover = app; bar_dirty = true; }
        if (left_pressed) {
            bar_capture = true;
            if (over_bar && pointer_x < AETHER_BAR_LAUNCH_WIDTH) {
                menu_open = !menu_open;
                if (menu_open) {
                    menu_query[0] = '\0';
                    menu_selected = aether_menu_app_for_row(0, menu_query);
                } else {
                    menu_query[0] = '\0';
                    menu_selected = -1;
                }
                bar_dirty = true;
            } else if (over_menu && app >= 0) {
                if (controller && pending_launch < 0) pending_launch = app;
                menu_open = false;
                menu_query[0] = '\0';
                menu_selected = -1;
                bar_dirty = true;
            } else if (over_bar) {
                int slot = aether_bar_window_at(pointer_x, pointer_y);
                if (slot >= 0 && windows[slot].active) {
                    if (focused_window == (uint32_t)slot && !windows[slot].minimized)
                        minimize_window((uint32_t)slot);
                    else
                        activate_window((uint32_t)slot);
                }
                if (menu_open) { menu_open = false; bar_dirty = true; }
            } else if (menu_open && !over_menu) {
                menu_open = false;
                bar_dirty = true;
            }
        }
        if (left_released) bar_capture = false;
        damage[damage_count++] = (struct repaint_rect){old_x, old_y,
            (int64_t)old_x + CURSOR_WIDTH, (int64_t)old_y + CURSOR_HEIGHT};
        damage[damage_count++] = (struct repaint_rect){pointer_x, pointer_y,
            (int64_t)pointer_x + CURSOR_WIDTH, (int64_t)pointer_y + CURSOR_HEIGHT};
        (void)repaint_regions(damage, damage_count);
        return;
    }
    if (left_pressed && target < 0 && controller && pending_launch < 0) {
        int icon = aether_desktop_icon_at(pointer_x, pointer_y);
        if (icon >= 0) pending_launch = icon;
    }
    if (left_pressed && target >= 0 &&
        in_maximize_button(&windows[target], pointer_x, pointer_y)) {
        activate_window((uint32_t)target);
        (void)toggle_maximize((uint32_t)target);
        bar_capture = true;
        damage[damage_count++] = (struct repaint_rect){old_x, old_y,
            (int64_t)old_x + CURSOR_WIDTH, (int64_t)old_y + CURSOR_HEIGHT};
        damage[damage_count++] = (struct repaint_rect){pointer_x, pointer_y,
            (int64_t)pointer_x + CURSOR_WIDTH, (int64_t)pointer_y + CURSOR_HEIGHT};
        (void)repaint_regions(damage, damage_count);
        return;
    }
    if (left_pressed && target >= 0 &&
        in_close_button(&windows[target], pointer_x, pointer_y)) {
        activate_window((uint32_t)target);
        windows[target].close_requested = true;
        bar_capture = true;
        damage[damage_count++] = (struct repaint_rect){old_x, old_y,
            (int64_t)old_x + CURSOR_WIDTH, (int64_t)old_y + CURSOR_HEIGHT};
        damage[damage_count++] = (struct repaint_rect){pointer_x, pointer_y,
            (int64_t)pointer_x + CURSOR_WIDTH, (int64_t)pointer_y + CURSOR_HEIGHT};
        (void)repaint_regions(damage, damage_count);
        return;
    }
    if (left_pressed && target >= 0 &&
        in_minimize_button(&windows[target], pointer_x, pointer_y)) {
        minimize_window((uint32_t)target);
        /* Consume the matching release so it cannot reach another client. */
        bar_capture = true;
        damage[damage_count++] = (struct repaint_rect){old_x, old_y,
            (int64_t)old_x + CURSOR_WIDTH, (int64_t)old_y + CURSOR_HEIGHT};
        damage[damage_count++] = (struct repaint_rect){pointer_x, pointer_y,
            (int64_t)pointer_x + CURSOR_WIDTH, (int64_t)pointer_y + CURSOR_HEIGHT};
        (void)repaint_regions(damage, damage_count);
        return;
    }
    if (left_pressed && target >= 0) {
        uint32_t previous_focus = focused_window;
        set_focus((uint32_t)target);
        windows[target].z_order = ++next_z_order;
        bool resize_grip = in_resize_grip(&windows[target], pointer_x, pointer_y);
        resize_window = resize_grip ? (uint32_t)target : NO_WINDOW;
        drag_window = !resize_grip && !windows[target].maximized_pixels &&
                      in_titlebar(&windows[target], pointer_x, pointer_y) ?
                      (uint32_t)target : NO_WINDOW;
        if (previous_focus < AETHER_WINDOW_MAX_COUNT &&
            windows[previous_focus].active) {
            struct user_window *previous = &windows[previous_focus];
            damage[damage_count++] = (struct repaint_rect) {
                previous->x, previous->y,
                (int64_t)previous->x + frame_width(previous),
                (int64_t)previous->y + frame_height(previous),
            };
        }
        struct user_window *raised = &windows[target];
        damage[damage_count++] = (struct repaint_rect) {
            raised->x, raised->y,
            (int64_t)raised->x + frame_width(raised),
            (int64_t)raised->y + frame_height(raised),
        };
    }
    if (!left_pressed && resize_window < AETHER_WINDOW_MAX_COUNT &&
        (mouse->buttons & 1u) != 0 && windows[resize_window].active &&
        (mouse->delta_x != 0 || mouse->delta_y != 0)) {
        struct user_window *window = &windows[resize_window];
        uint32_t old_width = window->width;
        uint32_t old_height = window->height;
        int32_t max_width = (int32_t)(SCREEN_WIDTH -
            (uint32_t)window->x - 2u * AETHER_WINDOW_FRAME_BORDER);
        int32_t max_height = (int32_t)(AETHER_BAR_TOP -
            (uint32_t)window->y - AETHER_WINDOW_TITLEBAR_HEIGHT -
            2u * AETHER_WINDOW_FRAME_BORDER);
        int32_t min_width = (int32_t)MIN_WINDOW_WIDTH;
        int32_t min_height = (int32_t)MIN_WINDOW_HEIGHT;
        if (max_width > (int32_t)window_stride(window))
            max_width = (int32_t)window_stride(window);
        uint32_t capacity_height = window->large_pixels ? AETHER_WINDOW_LARGE_HEIGHT : AETHER_WINDOW_MAX_HEIGHT;
        if (max_height > (int32_t)capacity_height) max_height = (int32_t)capacity_height;
        if (max_width < min_width) min_width = max_width;
        if (max_height < min_height) min_height = max_height;
        int32_t new_width = (int32_t)old_width + mouse->delta_x;
        int32_t new_height = (int32_t)old_height + mouse->delta_y;
        if (new_width < min_width) new_width = min_width;
        if (new_height < min_height) new_height = min_height;
        if (new_width > max_width) new_width = max_width;
        if (new_height > max_height) new_height = max_height;
        if ((uint32_t)new_width != old_width || (uint32_t)new_height != old_height) {
            uint32_t old_frame_width = frame_width(window);
            uint32_t old_frame_height = frame_height(window);
            resize_pixels(window, (uint32_t)new_width, (uint32_t)new_height);
            damage[damage_count++] = (struct repaint_rect) {
                window->x, window->y,
                (int64_t)window->x + old_frame_width,
                (int64_t)window->y + old_frame_height,
            };
            damage[damage_count++] = (struct repaint_rect) {
                window->x, window->y,
                (int64_t)window->x + frame_width(window),
                (int64_t)window->y + frame_height(window),
            };
        }
        target = (int)resize_window;
    } else if (!left_pressed && drag_window < AETHER_WINDOW_MAX_COUNT &&
        (mouse->buttons & 1u) != 0 &&
        windows[drag_window].active &&
        (mouse->delta_x != 0 || mouse->delta_y != 0)) {
        struct user_window *window = &windows[drag_window];
        int32_t old_window_x = window->x;
        int32_t old_window_y = window->y;
        int32_t max_x = (int32_t)(SCREEN_WIDTH - frame_width(window));
        int32_t max_y = (int32_t)(AETHER_BAR_TOP - frame_height(window));
        window->x += mouse->delta_x;
        window->y += mouse->delta_y;
        if (window->x < 0) window->x = 0;
        if (window->y < 0) window->y = 0;
        if (window->x > max_x) window->x = max_x;
        if (window->y > max_y) window->y = max_y;
        damage[damage_count++] = (struct repaint_rect) {
            old_window_x, old_window_y,
            (int64_t)old_window_x + frame_width(window),
            (int64_t)old_window_y + frame_height(window),
        };
        damage[damage_count++] = (struct repaint_rect) {
            window->x, window->y,
            (int64_t)window->x + frame_width(window),
            (int64_t)window->y + frame_height(window),
        };
        target = (int)drag_window;
    }
    if (left_released && resize_window < AETHER_WINDOW_MAX_COUNT &&
        windows[resize_window].active) target = (int)resize_window;
    if (left_released && drag_window < AETHER_WINDOW_MAX_COUNT &&
        windows[drag_window].active) target = (int)drag_window;
    damage[damage_count++] = (struct repaint_rect) {
        old_x, old_y, (int64_t)old_x + CURSOR_WIDTH,
        (int64_t)old_y + CURSOR_HEIGHT,
    };
    damage[damage_count++] = (struct repaint_rect) {
        pointer_x, pointer_y, (int64_t)pointer_x + CURSOR_WIDTH,
        (int64_t)pointer_y + CURSOR_HEIGHT,
    };
    (void)repaint_regions(damage, damage_count);
    if (left_released && resize_window < AETHER_WINDOW_MAX_COUNT && windows[resize_window].active)
        windows[resize_window].resize_dirty = true;
    if (target < 0) {
        if (left_released) {
            drag_window = NO_WINDOW;
            resize_window = NO_WINDOW;
        }
        return;
    }
    struct aether_window_event event = {
        .type = AETHER_WINDOW_EVENT_MOUSE,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = (uint32_t)target,
        .code = (uint16_t)(pointer_x - windows[target].x - (int32_t)AETHER_WINDOW_FRAME_BORDER) |
            ((uint32_t)(uint16_t)(pointer_y - windows[target].y -
              (int32_t)(AETHER_WINDOW_TITLEBAR_HEIGHT + AETHER_WINDOW_FRAME_BORDER)) << 16),
        .delta_x = mouse->delta_x,
        .delta_y = mouse->delta_y,
        .x = pointer_x,
        .y = pointer_y,
        .buttons = mouse->buttons,
        .wheel_delta = mouse->wheel_delta,
    };
    (void)queue_event(windows[target].owner, &event);
    if (left_released) {
        drag_window = NO_WINDOW;
        resize_window = NO_WINDOW;
    }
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

static bool repaint_region(struct repaint_rect region,
                           const uint32_t *layers, uint32_t layer_count) {
    int64_t left = region.left;
    int64_t top = region.top;
    int64_t right = region.right;
    int64_t bottom = region.bottom;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > SCREEN_WIDTH) right = SCREEN_WIDTH;
    if (bottom > SCREEN_HEIGHT) bottom = SCREEN_HEIGHT;
    if (left >= right || top >= bottom) return true;

    char titles[4][17] = {{0}};
    if (bottom > AETHER_MENU_TOP) {
        for (unsigned slot = 0; slot < 4; ++slot)
            for (unsigned c = 0; c <= AETHER_WINDOW_TITLE_MAX; ++c)
                titles[slot][c] = windows[slot].title[c];
    }
    for (int64_t y = top; y < bottom; ++y) {
        for (int64_t chunk_x = left; chunk_x < right;) {
            uint32_t count = (uint32_t)(right - chunk_x);
            if (count > REPAINT_CHUNK) count = REPAINT_CHUNK;
            for (uint32_t column = 0; column < count; ++column) {
                int64_t x = chunk_x + column;
                uint32_t pixel = desktop_config.theme == 0
                    ? aether_wallpaper_pixel((unsigned)x, (unsigned)y)
                    : aether_desktop_theme_color(desktop_config.theme);
                uint32_t icon = aether_desktop_icon_pixel((int)x, (int)y, hovered_icon, icon_phase);
                if (icon) pixel = blend(icon, pixel);
                for (uint32_t layer = 0; layer < layer_count; ++layer) {
                    const struct user_window *window = &windows[layers[layer]];
                    if (x < window->x || y < window->y ||
                        x >= (int64_t)window->x + frame_width(window) ||
                        y >= (int64_t)window->y + frame_height(window)) continue;
                    uint32_t right_edge = (uint32_t)window->x +
                                          frame_width(window) - 1u;
                    uint32_t bottom_edge = (uint32_t)window->y +
                                           frame_height(window) - 1u;
                    if (x == window->x || x == right_edge || y == window->y ||
                        y == bottom_edge) {
                        pixel = UINT32_C(0xff10151c);
                    } else if (y <= window->y +
                               (int32_t)AETHER_WINDOW_TITLEBAR_HEIGHT) {
                        pixel = window->focused ? UINT32_C(0xff285a9c) :
                                                  UINT32_C(0xff424b57);
                        uint32_t text = 0;
                        if (window->width < 32u ||
                            x < (int64_t)window->x + frame_width(window) -
                                (window->width >= 64u ? 48 : window->width >= 48u ? 32 : 16))
                            text = aether_bar_text_pixel((int)x, (int)y,
                                window->x + 8, window->y + 3, window->title, 2);
                        if (window->width >= 32u) {
                            int64_t bx = x - ((int64_t)window->x + frame_width(window) - (window->width >= 48u ? 29 : 13));
                            int64_t by = y - window->y;
                            if (bx >= 0 && bx < 8 && by == 11) text = UINT32_C(0xffe6f1fa);
                            if (window->width >= 64u) {
                                int64_t mx = x - ((int64_t)window->x + frame_width(window) - 45);
                                int64_t my = by - 5;
                                if (mx >= 0 && mx < 8 && my >= 0 && my < 8) {
                                    bool outline = mx == 0 || mx == 7 || my == 0 || my == 7;
                                    if (window->maximized_pixels)
                                        outline = ((mx == 0 || mx == 5 || my == 2 || my == 7) &&
                                                   mx <= 5 && my >= 2) ||
                                                  ((mx == 2 || my == 0 || mx == 7 || my == 5) &&
                                                   mx >= 2 && my <= 5);
                                    if (outline) text = UINT32_C(0xffe6f1fa);
                                }
                            }
                            if (window->width >= 48u) {
                                int64_t cx = x - ((int64_t)window->x + frame_width(window) - 13);
                                int64_t cy = by - 5;
                                if (cx >= 0 && cx < 8 && cy >= 0 && cy < 8 &&
                                    (cx == cy || cx + cy == 7)) text = UINT32_C(0xffe6f1fa);
                            }
                        }
                        if (text) pixel = text;
                    } else {
                        uint32_t client_x = (uint32_t)(x - window->x) -
                                            AETHER_WINDOW_FRAME_BORDER;
                        uint32_t client_y = (uint32_t)(y - window->y) -
                                            AETHER_WINDOW_TITLEBAR_HEIGHT -
                                            AETHER_WINDOW_FRAME_BORDER;
                        size_t offset = (size_t)client_y * window_stride(window) + client_x;
                        pixel = blend(window_pixels_read(window)[offset], pixel);
                        uint32_t grip_x = right_edge - (uint32_t)x;
                        uint32_t grip_y = bottom_edge - (uint32_t)y;
                        if (grip_x > 0 && grip_y > 0 &&
                            grip_x < RESIZE_GRIP_SIZE &&
                            grip_y < RESIZE_GRIP_SIZE &&
                            (grip_x == grip_y || grip_x == grip_y + 3u ||
                             grip_y == grip_x + 3u))
                            pixel = UINT32_C(0xffb7c2d0);
                    }
                }
                if (y >= AETHER_MENU_TOP) {
                    uint32_t active_mask = 0, minimized_mask = 0;
                    for (unsigned slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
                        if (windows[slot].active) active_mask |= 1u << slot;
                        if (windows[slot].active && windows[slot].minimized) minimized_mask |= 1u << slot;
                    }
                    uint32_t bar = aether_bar_pixel((int)x, (int)y, menu_open, menu_hover,
                        active_mask, minimized_mask, focused_window, titles, bar_clock,
                        menu_query, menu_selected);
                    if (bar) pixel = bar;
                }
                int64_t cursor_column = x - pointer_x;
                int64_t cursor_row = y - pointer_y;
                if (cursor_column >= 0 && cursor_column < CURSOR_WIDTH &&
                    cursor_row >= 0 && cursor_row < CURSOR_HEIGHT) {
                    char shape = cursor_shape[cursor_row][cursor_column];
                    if (shape == '#') pixel = UINT32_C(0xff000000);
                    else if (shape == '+') pixel = UINT32_C(0xffffffff);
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
    return true;
}

static bool repaint_regions(const struct repaint_rect *regions, size_t count) {
    if (regions == 0 || count == 0 || count > DAMAGE_REGION_CAPACITY) return false;
#if AETHER_COMPOSITOR_PROFILE
    uint64_t profile_start = profile_clock();
#endif
    struct repaint_rect pending[DAMAGE_REGION_CAPACITY];
    size_t pending_count = 0;
    for (size_t i = 0; i < count; ++i) {
        struct repaint_rect region = regions[i];
        if (region.left < 0) region.left = 0;
        if (region.top < 0) region.top = 0;
        if (region.right > SCREEN_WIDTH) region.right = SCREEN_WIDTH;
        if (region.bottom > SCREEN_HEIGHT) region.bottom = SCREEN_HEIGHT;
        if (region.left < region.right && region.top < region.bottom)
            pending[pending_count++] = region;
    }

    bool merged;
    do {
        merged = false;
        for (size_t i = 0; i < pending_count && !merged; ++i) {
            for (size_t j = i + 1u; j < pending_count; ++j) {
                const struct repaint_rect a = pending[i];
                const struct repaint_rect b = pending[j];
                struct repaint_rect bounds = {
                    .left = a.left < b.left ? a.left : b.left,
                    .top = a.top < b.top ? a.top : b.top,
                    .right = a.right > b.right ? a.right : b.right,
                    .bottom = a.bottom > b.bottom ? a.bottom : b.bottom,
                };
                int64_t area_a = (a.right - a.left) * (a.bottom - a.top);
                int64_t area_b = (b.right - b.left) * (b.bottom - b.top);
                int64_t area_bounds = (bounds.right - bounds.left) *
                                      (bounds.bottom - bounds.top);
                if (area_bounds * 100 > (area_a + area_b) *
                    (100u + AETHER_DAMAGE_MERGE_EXTRA_PERCENT)) continue;
                pending[i] = bounds;
                for (size_t move = j + 1u; move < pending_count; ++move)
                    pending[move - 1u] = pending[move];
                --pending_count;
                merged = true;
                break;
            }
        }
    } while (merged);

    uint32_t layers[AETHER_WINDOW_MAX_COUNT];
    uint32_t layer_count = 0;
    for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
        if (!windows[slot].active || windows[slot].minimized) continue;
        uint32_t position = layer_count;
        while (position > 0 &&
               windows[layers[position - 1u]].z_order > windows[slot].z_order) {
            layers[position] = layers[position - 1u];
            --position;
        }
        layers[position] = slot;
        ++layer_count;
    }
    for (size_t i = 0; i < pending_count; ++i)
        if (!repaint_region(pending[i], layers, layer_count)) return false;
    bool presented = aether_call3(AETHER_SYS_SURFACE_PRESENT, surface_handle, 0, 0) == 0;
#if AETHER_COMPOSITOR_PROFILE
    uint64_t profile_end = profile_clock(), pixels = 0;
    for (size_t i = 0; i < pending_count; ++i)
        pixels += (uint64_t)(pending[i].right - pending[i].left) *
                  (uint64_t)(pending[i].bottom - pending[i].top);
    profile_repaint(pixels, profile_end - profile_start, pending_count);
#endif
    return presented;
}

static void update_icon_hover(void) {
    int next = pointer_y < AETHER_BAR_TOP &&
        !(menu_open && aether_menu_contains(pointer_x, pointer_y)) &&
        hit_test(pointer_x, pointer_y) < 0 ? aether_desktop_icon_at(pointer_x, pointer_y) : -1;
    uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    int previous = hovered_icon;
    unsigned phase = icon_phase;
    if (next != previous) {
        hovered_icon = next;
        hover_started = now;
        icon_phase = 0;
    } else if (next >= 0 && desktop_config.motion) {
        icon_phase = aether_icon_frame_at(next, now - hover_started);
    } else {
        icon_phase = 0;
    }
    if (previous == hovered_icon && phase == icon_phase) return;
    struct repaint_rect damage[2];
    size_t count = 0;
    if (previous >= 0) {
        int y = aether_desktop_icon_y(previous);
        damage[count++] = (struct repaint_rect){AETHER_DESKTOP_ICON_X, y,
            AETHER_DESKTOP_ICON_X + AETHER_DESKTOP_ICON_WIDTH, y + AETHER_DESKTOP_ICON_HEIGHT};
    }
    if (hovered_icon >= 0 && hovered_icon != previous) {
        int y = aether_desktop_icon_y(hovered_icon);
        damage[count++] = (struct repaint_rect){AETHER_DESKTOP_ICON_X, y,
            AETHER_DESKTOP_ICON_X + AETHER_DESKTOP_ICON_WIDTH, y + AETHER_DESKTOP_ICON_HEIGHT};
    }
    if (count) (void)repaint_regions(damage, count);
}

static int64_t handle_request(uint64_t sender,
                              const struct aether_window_request *request,
                              uint32_t *window_result) {
    *window_result = 0;
    if (request->operation == AETHER_WINDOW_SET_DESKTOP_CONFIG) {
        if (!settings_task || sender != settings_task ||
            request->window >= AETHER_WINDOW_MAX_COUNT ||
            !windows[request->window].active || windows[request->window].owner != sender)
            return -(int64_t)AETHER_EACCES;
        if (request->color >= AETHER_DESKTOP_THEME_COUNT || request->width > 1)
            return -(int64_t)AETHER_EINVAL;
        struct aether_desktop_config previous = desktop_config;
        unsigned previous_phase = icon_phase;
        uint64_t previous_started = hover_started;
        desktop_config = (struct aether_desktop_config){request->color, request->width != 0};
        if (desktop_config.motion != previous.motion) {
            icon_phase = 0;
            hover_started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        }
        if (!repaint(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT)) {
            desktop_config = previous;
            icon_phase = previous_phase;
            hover_started = previous_started;
            (void)repaint(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
            return -5;
        }
        *window_result = request->window;
        return 0;
    }
    if (request->operation == AETHER_WINDOW_OPEN) {
        if (request->width == 0 || request->height == 0 ||
            request->width > AETHER_WINDOW_LARGE_WIDTH ||
            request->height > AETHER_WINDOW_LARGE_HEIGHT || request->x < 0 ||
            request->y < 0 ||
            (uint64_t)(uint32_t)request->x + request->width +
                2u * AETHER_WINDOW_FRAME_BORDER > SCREEN_WIDTH ||
            (uint64_t)(uint32_t)request->y + request->height +
                AETHER_WINDOW_TITLEBAR_HEIGHT +
                2u * AETHER_WINDOW_FRAME_BORDER > SCREEN_HEIGHT)
            return -(int64_t)AETHER_EINVAL;
        for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot)
            if (windows[slot].active && windows[slot].owner == sender)
                return -(int64_t)AETHER_EBUSY;
        for (uint32_t slot = 0; slot < AETHER_WINDOW_MAX_COUNT; ++slot) {
            struct user_window *window = &windows[slot];
            if (window->active) continue;
            if (request->width > AETHER_WINDOW_MAX_WIDTH ||
                request->height > AETHER_WINDOW_MAX_HEIGHT) {
                size_t bytes = AETHER_WINDOW_LARGE_WIDTH * AETHER_WINDOW_LARGE_HEIGHT * sizeof(uint32_t);
                window->large_pixels = aether_memory_map((bytes + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
                if (!window->large_pixels) return -12;
            } else {
                size_t bytes = AETHER_WINDOW_MAX_WIDTH * AETHER_WINDOW_MAX_HEIGHT * sizeof(uint32_t);
                window->pixels = aether_memory_map((bytes + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
                if (!window->pixels) return -12;
            }
            window->owner = sender;
            window->x = request->x;
            window->y = request->y;
            int32_t max_y = AETHER_BAR_TOP - (int32_t)(request->height +
                AETHER_WINDOW_TITLEBAR_HEIGHT + 2u * AETHER_WINDOW_FRAME_BORDER);
            if (window->y > max_y) window->y = max_y;
            window->title[0] = 'W'; window->title[1] = 'I'; window->title[2] = 'N';
            window->title[3] = ' '; window->title[4] = (char)('1' + slot);
            window->title[5] = 0;
            window->width = request->width;
            window->height = request->height;
            window->z_order = ++next_z_order;
            window->focused = false;
            window->minimized = false;
            window->close_requested = false;
            window->resize_dirty = false;
            window->stale_maximized = false;
            window->focus_dirty = false;
            window->active = 1;
            if (!window->large_pixels)
                for (uint32_t i = 0; i < AETHER_WINDOW_MAX_WIDTH *
                                         AETHER_WINDOW_MAX_HEIGHT; ++i)
                    window->pixels[i] = 0;
            window->bitmap_dirty = false;
            uint32_t previous_focus = focused_window;
            set_focus(slot);
            struct repaint_rect damage[2] = {{
                window->x, window->y, (int64_t)window->x + frame_width(window),
                (int64_t)window->y + frame_height(window)
            }};
            size_t count = 1;
            if (previous_focus < AETHER_WINDOW_MAX_COUNT && windows[previous_focus].active) {
                struct user_window *previous = &windows[previous_focus];
                damage[count++] = (struct repaint_rect) {
                    previous->x, previous->y, (int64_t)previous->x + frame_width(previous),
                    (int64_t)previous->y + frame_height(previous)
                };
            }
            if (!repaint_regions(damage, count)) {
                set_focus(previous_focus);
                window->active = 0;
                window->owner = 0;
                release_window_pixels(window);
                (void)repaint(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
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

    if (request->operation == AETHER_WINDOW_ACK_RESIZE) {
        if (request->width == window->width && request->height == window->height)
            window->stale_maximized = false;
        return 0;
    }

    if (request->operation == AETHER_WINDOW_PRESENT) {
        if (window->bitmap_dirty) {
            int64_t left = (int64_t)window->x + AETHER_WINDOW_FRAME_BORDER;
            int64_t top = (int64_t)window->y + AETHER_WINDOW_TITLEBAR_HEIGHT + AETHER_WINDOW_FRAME_BORDER;
            if (!repaint(left, top, left + window->width, top + window->height)) return -5;
            window->bitmap_dirty = false;
        }
        return 0;
    }

    if (request->operation == AETHER_WINDOW_FILL_RECT ||
        request->operation == AETHER_WINDOW_BUFFER_FILL) {
        uint32_t bound_width = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_WIDTH : window->width;
        uint32_t bound_height = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_HEIGHT : window->height;
        if (request->width == 0 || request->height == 0 || request->x < 0 ||
            request->y < 0 || (uint32_t)request->x > bound_width ||
            (uint32_t)request->y > bound_height ||
            request->width > bound_width - (uint32_t)request->x ||
            request->height > bound_height - (uint32_t)request->y)
            return -(int64_t)AETHER_EINVAL;
        uint32_t x = (uint32_t)request->x, y = (uint32_t)request->y;
        uint32_t width = x < window->width ? window->width - x : 0;
        uint32_t height = y < window->height ? window->height - y : 0;
        if (width > request->width) width = request->width;
        if (height > request->height) height = request->height;
        for (uint32_t row = 0; row < height; ++row) {
            size_t start = (size_t)(y + row) * window_stride(window) + x;
            for (uint32_t column = 0; column < width; ++column)
                window_pixels(window)[start + column] = request->color;
        }
        if (request->operation == AETHER_WINDOW_BUFFER_FILL) {
            window->bitmap_dirty = true;
            return 0;
        }
        int64_t left = (int64_t)window->x + AETHER_WINDOW_FRAME_BORDER +
                       request->x;
        int64_t top = (int64_t)window->y + AETHER_WINDOW_TITLEBAR_HEIGHT +
                      AETHER_WINDOW_FRAME_BORDER + request->y;
        if (!width || !height) return 0;
        if (!repaint(left, top, left + width, top + height))
            return -5;
        return 0;
    }

    if (request->operation == AETHER_WINDOW_SET_TITLE) {
        const uint8_t *bytes = (const uint8_t *)request + offsetof(struct aether_window_request, x);
        unsigned length = 0;
        while (length < AETHER_WINDOW_TITLE_MAX && bytes[length]) {
            if (bytes[length] < 32 || bytes[length] > 126) return -(int64_t)AETHER_EINVAL;
            ++length;
        }
        if (!length) return -(int64_t)AETHER_EINVAL;
        for (unsigned i = 0; i < length; ++i) window->title[i] = (char)bytes[i];
        window->title[length] = 0;
        bar_dirty = true;
        if (!repaint(window->x, window->y,
                     (int64_t)window->x + frame_width(window),
                     (int64_t)window->y + AETHER_WINDOW_TITLEBAR_HEIGHT +
                         AETHER_WINDOW_FRAME_BORDER)) return -5;
        return 0;
    }

    if (request->operation == AETHER_WINDOW_MOVE) {
        if (window->maximized_pixels) return -(int64_t)AETHER_EBUSY;
        if (request->x < 0 || request->y < 0 ||
            (uint64_t)(uint32_t)request->x + frame_width(window) > SCREEN_WIDTH ||
            (uint64_t)(uint32_t)request->y + frame_height(window) > AETHER_BAR_TOP)
            return -(int64_t)AETHER_EINVAL;
        int32_t old_x = window->x;
        int32_t old_y = window->y;
        uint32_t width = frame_width(window);
        uint32_t height = frame_height(window);
        window->x = request->x;
        window->y = request->y;
        const struct repaint_rect damage[] = {
            {old_x, old_y, (int64_t)old_x + width, (int64_t)old_y + height},
            {window->x, window->y, (int64_t)window->x + width,
             (int64_t)window->y + height},
        };
        return repaint_regions(damage, sizeof(damage) / sizeof(damage[0])) ?
               0 : -5;
    }

    if (request->operation == AETHER_WINDOW_RESIZE) {
        if (window->maximized_pixels) return -(int64_t)AETHER_EBUSY;
        if (request->width < MIN_WINDOW_WIDTH ||
            request->height < MIN_WINDOW_HEIGHT ||
            request->width > (window->large_pixels ? AETHER_WINDOW_LARGE_WIDTH : AETHER_WINDOW_MAX_WIDTH) ||
            request->height > (window->large_pixels ? AETHER_WINDOW_LARGE_HEIGHT : AETHER_WINDOW_MAX_HEIGHT) ||
            (uint64_t)(uint32_t)window->x + request->width +
                2u * AETHER_WINDOW_FRAME_BORDER > SCREEN_WIDTH ||
            (uint64_t)(uint32_t)window->y + request->height +
                AETHER_WINDOW_TITLEBAR_HEIGHT +
                2u * AETHER_WINDOW_FRAME_BORDER > AETHER_BAR_TOP)
            return -(int64_t)AETHER_EINVAL;
        uint32_t old_frame_width = frame_width(window);
        uint32_t old_frame_height = frame_height(window);
        resize_pixels(window, request->width, request->height);
        const struct repaint_rect damage[] = {
            {window->x, window->y,
             (int64_t)window->x + old_frame_width,
             (int64_t)window->y + old_frame_height},
            {window->x, window->y,
             (int64_t)window->x + frame_width(window),
             (int64_t)window->y + frame_height(window)},
        };
        return repaint_regions(damage, sizeof(damage) / sizeof(damage[0])) ?
               0 : -5;
    }

    if (request->operation == AETHER_WINDOW_CLOSE) {
        int32_t x = window->x;
        int32_t y = window->y;
        uint32_t width = window->width;
        uint32_t height = window->height;
        window->active = 0;
        bar_dirty = true;
        release_window_pixels(window);
        window->owner = 0;
        window->z_order = 0;
        bool was_focused = focused_window == request->window;
        window->focused = false;
        window->focus_dirty = false;
        if (was_focused) set_focus(topmost_window());
        if (drag_window == request->window) drag_window = NO_WINDOW;
        if (resize_window == request->window) resize_window = NO_WINDOW;
        struct repaint_rect damage[2] = {
            {x, y, (int64_t)x + width + 2u * AETHER_WINDOW_FRAME_BORDER,
             (int64_t)y + height + AETHER_WINDOW_TITLEBAR_HEIGHT +
                 2u * AETHER_WINDOW_FRAME_BORDER},
        };
        size_t damage_count = 1;
        if (was_focused && focused_window < AETHER_WINDOW_MAX_COUNT &&
            windows[focused_window].active) {
            struct user_window *next = &windows[focused_window];
            damage[damage_count++] = (struct repaint_rect) {
                next->x, next->y,
                (int64_t)next->x + frame_width(next),
                (int64_t)next->y + frame_height(next),
            };
        }
        return repaint_regions(damage, damage_count) ? 0 : -5;
    }
    return -(int64_t)AETHER_EINVAL;
}

static void text_glyph(char c, uint8_t rows[5]) {
    static const uint8_t lower[26][5] = {
        {0,3,5,5,3},{4,4,6,5,6},{0,3,4,4,3},{1,1,3,5,3},
        {0,2,5,6,3},{1,2,7,2,2},{0,3,5,3,1},{4,4,6,5,5},
        {2,0,2,2,2},{1,0,1,5,2},{4,5,6,6,5},{6,2,2,2,3},
        {0,0,7,7,5},{0,0,6,5,5},{0,2,5,5,2},{0,6,5,6,4},
        {0,3,5,3,1},{0,0,6,4,4},{0,3,6,3,6},{2,7,2,2,1},
        {0,0,5,5,3},{0,0,5,5,2},{0,0,5,7,7},{0,0,5,2,5},
        {0,5,5,3,1},{0,0,7,2,7}
    };
    static const uint8_t punctuation[95][5] = {
        ['!' - 32]={2,2,2,0,2}, ['"' - 32]={5,5,0,0,0},
        ['#' - 32]={5,7,5,7,5}, ['$' - 32]={3,6,2,3,6},
        ['%' - 32]={5,1,2,4,5}, ['&' - 32]={2,5,2,5,3},
        ['\'' - 32]={2,2,0,0,0}, ['(' - 32]={1,2,2,2,1},
        [')' - 32]={4,2,2,2,4}, ['*' - 32]={0,5,2,5,0},
        ['+' - 32]={0,2,7,2,0}, [',' - 32]={0,0,0,2,4},
        [';' - 32]={0,2,0,2,4}, ['<' - 32]={1,2,4,2,1},
        ['=' - 32]={0,7,0,7,0}, ['>' - 32]={4,2,1,2,4},
        ['@' - 32]={2,5,7,4,3}, ['[' - 32]={3,2,2,2,3},
        ['\\' - 32]={4,4,2,1,1}, [']' - 32]={6,2,2,2,6},
        ['^' - 32]={2,5,0,0,0}, ['`' - 32]={4,2,0,0,0},
        ['{' - 32]={1,2,6,2,1}, ['|' - 32]={2,2,2,2,2},
        ['}' - 32]={4,2,3,2,4}, ['~' - 32]={0,3,6,0,0}
    };
    if (c >= 'a' && c <= 'z') {
        for (unsigned i = 0; i < 5; ++i) rows[i] = lower[c - 'a'][i];
    } else if (c >= 32 && c <= 126 && punctuation[(unsigned char)c - 32u][0] +
               punctuation[(unsigned char)c - 32u][1] +
               punctuation[(unsigned char)c - 32u][2] +
               punctuation[(unsigned char)c - 32u][3] +
               punctuation[(unsigned char)c - 32u][4]) {
        for (unsigned i = 0; i < 5; ++i) rows[i] = punctuation[(unsigned char)c - 32u][i];
    } else aether_window_ui_glyph(c, rows);
}

static int64_t handle_text(uint64_t sender, const struct aether_window_text *text) {
    const struct aether_window_request *r = &text->request;
    if (r->version != AETHER_WINDOW_PROTOCOL_VERSION || r->operation != AETHER_WINDOW_TEXT ||
        r->window >= AETHER_WINDOW_MAX_COUNT || !windows[r->window].active ||
        windows[r->window].owner != sender) return -(int64_t)AETHER_EACCES;
    struct user_window *window = &windows[r->window];
    uint32_t scale = r->width, count = r->height;
    uint32_t bw = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_WIDTH : window->width;
    uint32_t bh = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_HEIGHT : window->height;
    if (!scale || scale > 2 || !count || count > AETHER_WINDOW_TEXT_CAPACITY ||
        r->x < 0 || r->y < 0 || (uint32_t)r->x > bw || (uint32_t)r->y > bh ||
        count * 4u * scale > bw - (uint32_t)r->x || 5u * scale > bh - (uint32_t)r->y)
        return -(int64_t)AETHER_EINVAL;
    for (uint32_t i = 0; i < count; ++i)
        if ((uint8_t)text->characters[i] < 32 || (uint8_t)text->characters[i] > 126)
            return -(int64_t)AETHER_EINVAL;
    uint32_t *pixels = window_pixels(window), stride = window_stride(window);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t rows[5];
        text_glyph(text->characters[i], rows);
        for (uint32_t y = 0; y < 5u * scale && (uint32_t)r->y + y < window->height; ++y)
            for (uint32_t x = 0; x < 3u * scale; ++x) {
                uint32_t px = (uint32_t)r->x + i * 4u * scale + x;
                if (px < window->width && (rows[y / scale] & (1u << (2u - x / scale))))
                    pixels[((size_t)(uint32_t)r->y + y) * stride + px] = r->color;
            }
    }
    window->bitmap_dirty = true;
    return 0;
}

static int64_t handle_bitmap(uint64_t sender, const struct aether_window_bitmap *bitmap) {
    const struct aether_window_request *r = &bitmap->request;
    if (r->version != AETHER_WINDOW_PROTOCOL_VERSION || r->operation != AETHER_WINDOW_BITMAP ||
        r->window >= AETHER_WINDOW_MAX_COUNT || !windows[r->window].active ||
        windows[r->window].owner != sender) return -(int64_t)AETHER_EACCES;
    struct user_window *window = &windows[r->window];
    uint32_t bound_width = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_WIDTH : window->width;
    uint32_t bound_height = window->stale_maximized ? AETHER_WINDOW_MAXIMIZED_HEIGHT : window->height;
    if (r->x < 0 || r->y < 0 || !r->width || !r->height ||
        r->width > AETHER_WINDOW_BITMAP_SIDE || r->height > AETHER_WINDOW_BITMAP_SIDE ||
        (uint32_t)r->x > bound_width || (uint32_t)r->y > bound_height ||
        r->width > bound_width - (uint32_t)r->x ||
        r->height > bound_height - (uint32_t)r->y) return -(int64_t)AETHER_EINVAL;
    uint32_t *pixels = window_pixels(window), stride = window_stride(window);
    for (uint32_t y = 0; y < r->height && (uint32_t)r->y + y < window->height; ++y)
        for (uint32_t x = 0; x < r->width && (uint32_t)r->x + x < window->width; ++x)
            if (bitmap->rows[y] & (UINT16_C(0x8000) >> x))
                pixels[((size_t)(uint32_t)r->y + y) * stride + (uint32_t)r->x + x] = r->color;
    window->bitmap_dirty = true;
    return 0;
}

int64_t aether_main(void) {
    if (aether_call0(AETHER_SYS_ABI_VERSION) != 1) {
        aether_write("AETHER USER COMPOSITOR ABI MISMATCH\n",
                     sizeof("AETHER USER COMPOSITOR ABI MISMATCH\n") - 1u);
        return 1;
    }
    uint8_t config[AETHER_DESKTOP_CONFIG_MAX];
    int64_t length = aether_syscall6(AETHER_SYS_AFS_READ,
        (uintptr_t)AETHER_DESKTOP_CONFIG_NAME, sizeof(AETHER_DESKTOP_CONFIG_NAME) - 1,
        0, (uintptr_t)config, sizeof(config), 0);
    if (length > 0 && (size_t)length <= sizeof(config))
        (void)aether_desktop_config_parse(config, (size_t)length, &desktop_config);
    int64_t created = aether_call2(AETHER_SYS_SURFACE_CREATE,
                                   SCREEN_WIDTH, SCREEN_HEIGHT);
    if (created <= 0) {
        aether_write("AETHER USER COMPOSITOR SURFACE FAILED\n",
                     sizeof("AETHER USER COMPOSITOR SURFACE FAILED\n") - 1u);
        return 1;
    }
    surface_handle = (uint64_t)created;
    if (aether_call2(AETHER_SYS_SURFACE_FULLSCREEN, surface_handle, 1) != 0) {
        aether_write("AETHER USER COMPOSITOR FULLSCREEN FAILED\n",
                     sizeof("AETHER USER COMPOSITOR FULLSCREEN FAILED\n") - 1u);
        return 1;
    }
    if (aether_call3(AETHER_SYS_SURFACE_PRESENT, surface_handle, 0, 0) != 0) {
        aether_write("AETHER USER COMPOSITOR PRESENT FAILED\n",
                     sizeof("AETHER USER COMPOSITOR PRESENT FAILED\n") - 1u);
        return 1;
    }
    if (!repaint(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT)) {
        aether_write("AETHER USER COMPOSITOR CURSOR FAILED\n",
                     sizeof("AETHER USER COMPOSITOR CURSOR FAILED\n") - 1u);
        return 1;
    }
    aether_write("AETHER USER COMPOSITOR SERVICE READY\n",
                 sizeof("AETHER USER COMPOSITOR SERVICE READY\n") - 1u);

    uint8_t message[64];
    for (;;) {
        uint64_t sender = 0;
        int64_t length = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM,
            (uintptr_t)message, sizeof(message), (uintptr_t)&sender);
        if (length == (int64_t)sizeof(struct aether_desktop_control)) {
            struct aether_desktop_control control;
            /* IPC messages are byte-aligned. */
            for (size_t i = 0; i < sizeof(control); ++i)
                ((uint8_t *)&control)[i] = message[i];
            if (control.magic == AETHER_DESKTOP_CONTROL_MAGIC) {
                if (!controller && control.operation == AETHER_DESKTOP_CONTROL_INIT && !control.task)
                    controller = sender;
                else if (sender == controller && control.operation == AETHER_DESKTOP_CONTROL_SETTINGS)
                    settings_task = control.task;
            }
        } else if (length == (int64_t)sizeof(struct aether_window_bitmap)) {
            struct aether_window_bitmap bitmap;
            for (size_t i = 0; i < sizeof(bitmap); ++i) ((uint8_t *)&bitmap)[i] = message[i];
            int64_t status;
            if (bitmap.request.operation == AETHER_WINDOW_TEXT) {
                struct aether_window_text text;
                for (size_t i = 0; i < sizeof(text); ++i) ((uint8_t *)&text)[i] = message[i];
                status = handle_text(sender, &text);
            } else status = handle_bitmap(sender, &bitmap);
            (void)send_reply(sender, status, bitmap.request.window);
        } else if (length == (int64_t)sizeof(struct aether_window_request)) {
            int64_t status = -(int64_t)AETHER_EINVAL;
            uint32_t window = 0;
            struct aether_window_request request;
            for (size_t i = 0; i < sizeof(request); ++i) ((uint8_t *)&request)[i] = message[i];
            if (request.version == AETHER_WINDOW_PROTOCOL_VERSION)
                status = handle_request(sender, &request, &window);
            (void)send_reply(sender, status, window);
        }

        int64_t key = aether_call0(AETHER_SYS_INPUT_KEY_READ);
        if (key >= 0 && key <= UINT8_MAX) deliver_key((uint8_t)key);
        struct aether_mouse_event mouse;
        if (aether_call1(AETHER_SYS_INPUT_MOUSE_READ, (uintptr_t)&mouse) == 1)
            deliver_mouse(&mouse);

        update_icon_hover();
        uint64_t second = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) / 100u;
        if (second != clock_second) {
            clock_second = second;
            uint64_t utc = (uint64_t)aether_call0(AETHER_SYS_CLOCK_UTC);
            char next[11] = {'-', '-', '-', '-', '-', ' ', '-', '-', ':', '-', '-'};
            if (utc) {
                unsigned month = (unsigned)(utc / 100000000u % 100u);
                unsigned day = (unsigned)(utc / 1000000u % 100u);
                unsigned hh = (unsigned)(utc / 10000u % 100u);
                unsigned mm = (unsigned)(utc / 100u % 100u);
                next[0] = (char)('0' + month / 10u); next[1] = (char)('0' + month % 10u);
                next[2] = '-';
                next[3] = (char)('0' + day / 10u); next[4] = (char)('0' + day % 10u);
                next[6] = (char)('0' + hh / 10u); next[7] = (char)('0' + hh % 10u);
                next[8] = ':';
                next[9] = (char)('0' + mm / 10u); next[10] = (char)('0' + mm % 10u);
            }
            for (unsigned i = 0; i < sizeof(next); ++i) {
                if (bar_clock[i] != next[i]) { bar_clock[i] = next[i]; bar_dirty = true; }
            }
            bar_clock[sizeof(next)] = '\0';
        }
        if (bar_dirty) {
            bar_dirty = false;
            const struct repaint_rect regions[] = {
                {0, AETHER_BAR_TOP, SCREEN_WIDTH, SCREEN_HEIGHT},
                {AETHER_MENU_LEFT, AETHER_MENU_TOP, AETHER_MENU_RIGHT, AETHER_MENU_BOTTOM}
            };
            (void)repaint_regions(regions, sizeof(regions) / sizeof(regions[0]));
        }
        if (controller && pending_launch >= 0) {
            struct aether_desktop_control launch = {
                AETHER_DESKTOP_CONTROL_MAGIC, AETHER_DESKTOP_CONTROL_LAUNCH,
                (uint64_t)pending_launch
            };
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, controller,
                (uintptr_t)&launch, sizeof(launch));
            if (sent != -(int64_t)AETHER_EAGAIN) pending_launch = -1;
        }
        close_exited_clients();
        flush_events();
        (void)aether_call0(AETHER_SYS_YIELD);
    }
}
