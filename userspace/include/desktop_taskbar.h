#ifndef AETHER_DESKTOP_TASKBAR_H
#define AETHER_DESKTOP_TASKBAR_H
#include "desktop_icons.h"

#define AETHER_BAR_TOP 370
#define AETHER_BAR_LAUNCH_WIDTH 86
#define AETHER_BAR_CLOCK_LEFT 562
#define AETHER_BAR_BUTTON_LEFT 92
#define AETHER_BAR_BUTTON_WIDTH 115
#define AETHER_MENU_LEFT 5
#define AETHER_MENU_TOP 192
#define AETHER_MENU_RIGHT 205
#define AETHER_MENU_BOTTOM 365
#define AETHER_MENU_ITEM_TOP 219
#define AETHER_MENU_ITEM_HEIGHT 24

static inline const char *aether_menu_app_name(int app) {
    static const char *const names[AETHER_DESKTOP_ICON_COUNT] = {
        "FILES", "SETTINGS", "EDITOR", "WEB", "TERMINAL", "GAMES"
    };
    return app >= 0 && app < AETHER_DESKTOP_ICON_COUNT ? names[app] : "";
}

static inline char aether_menu_upper(char value) {
    return value >= 'a' && value <= 'z' ? (char)(value - ('a' - 'A')) : value;
}

static inline unsigned aether_menu_query_length(const char *query) {
    unsigned length = 0;
    while (query && query[length]) ++length;
    return length;
}

static inline bool aether_menu_app_matches(int app, const char *query) {
    if (!query || !*query) return app >= 0 && app < AETHER_DESKTOP_ICON_COUNT;
    const char *name = aether_menu_app_name(app);
    for (const char *start = name; *start; ++start) {
        const char *left = start;
        const char *right = query;
        while (*left && *right && aether_menu_upper(*left) == aether_menu_upper(*right)) {
            ++left;
            ++right;
        }
        if (!*right) return true;
    }
    return false;
}

static inline int aether_menu_visible_count(const char *query) {
    int count = 0;
    for (int app = 0; app < AETHER_DESKTOP_ICON_COUNT; ++app)
        if (aether_menu_app_matches(app, query)) ++count;
    return count;
}

static inline int aether_menu_app_for_row(int row, const char *query) {
    if (row < 0) return -1;
    for (int app = 0; app < AETHER_DESKTOP_ICON_COUNT; ++app) {
        if (!aether_menu_app_matches(app, query)) continue;
        if (row-- == 0) return app;
    }
    return -1;
}

static inline int aether_menu_move_selection(int selected, int direction,
                                              const char *query) {
    int count = aether_menu_visible_count(query);
    if (count == 0) return -1;
    int row = 0;
    if (selected >= 0) {
        while (row < count && aether_menu_app_for_row(row, query) != selected) ++row;
    }
    if (row == count) row = direction > 0 ? -1 : 0;
    row = (row + (direction > 0 ? 1 : -1) + count) % count;
    return aether_menu_app_for_row(row, query);
}

/* All rectangles use exclusive right and bottom edges. */
static inline int aether_bar_window_at(int x, int y) {
    if (y < AETHER_BAR_TOP || y >= 400 || x < AETHER_BAR_BUTTON_LEFT ||
        x >= AETHER_BAR_CLOCK_LEFT) return -1;
    int slot = (x - AETHER_BAR_BUTTON_LEFT) / AETHER_BAR_BUTTON_WIDTH;
    return slot < 4 && (x - AETHER_BAR_BUTTON_LEFT) % AETHER_BAR_BUTTON_WIDTH < 110
           ? slot : -1;
}
static inline int aether_menu_app_at_query(int x, int y, const char *query) {
    if (x < AETHER_MENU_LEFT + 4 || x >= AETHER_MENU_RIGHT - 4 ||
        y < AETHER_MENU_ITEM_TOP || y >= AETHER_MENU_ITEM_TOP + aether_menu_visible_count(query) * AETHER_MENU_ITEM_HEIGHT)
        return -1;
    return aether_menu_app_for_row((y - AETHER_MENU_ITEM_TOP) / AETHER_MENU_ITEM_HEIGHT,
                                   query);
}
static inline int aether_menu_app_at(int x, int y) {
    return aether_menu_app_at_query(x, y, "");
}
static inline bool aether_menu_contains(int x, int y) {
    return x >= AETHER_MENU_LEFT && x < AETHER_MENU_RIGHT &&
           y >= AETHER_MENU_TOP && y < AETHER_MENU_BOTTOM;
}
static inline uint32_t aether_bar_text_pixel(int x, int y, int left, int top,
                                             const char *text, unsigned scale) {
    if (x < left || y < top || y >= top + (int)(5u * scale)) return 0;
    unsigned col = (unsigned)(x - left) / scale;
    unsigned character = col / 4u, bit = col % 4u;
    if (bit >= 3u) return 0;
    unsigned i = 0;
    while (i < character && text[i]) ++i;
    if (i != character || !text[i]) return 0;
    uint8_t rows[5];
    aether_window_ui_glyph(text[i], rows);
    return rows[(unsigned)(y - top) / scale] & (1u << (2u - bit))
        ? UINT32_C(0xffe6f1fa) : 0;
}
static inline uint32_t aether_bar_pixel(int x, int y, bool menu, int hover_app,
                                       unsigned active_mask, unsigned minimized_mask, unsigned focused,
                                       const char titles[4][17], const char clock[12],
                                       const char *query, int selected_app) {
    if (menu && aether_menu_contains(x, y)) {
        if (x == AETHER_MENU_LEFT || x == AETHER_MENU_RIGHT - 1 ||
            y == AETHER_MENU_TOP || y == AETHER_MENU_BOTTOM - 1) return 0xff42657du;
        uint32_t color = 0xff142b3du;
        int app = aether_menu_app_at_query(x, y, query);
        if (app >= 0) {
            int row = 0;
            while (row < AETHER_DESKTOP_ICON_COUNT &&
                   aether_menu_app_for_row(row, query) != app) ++row;
            if (app == hover_app || app == selected_app) color = 0xff245574u;
            int iy = AETHER_MENU_ITEM_TOP + row * AETHER_MENU_ITEM_HEIGHT;
            uint32_t art = aether_desktop_icon_art(app, x - 13, y - iy - 3, 0);
            if (art) return art;
            uint32_t text = aether_bar_text_pixel(x, y, 49, iy + 8,
                                                   aether_menu_app_name(app), 2);
            if (text) return text;
        } else {
            uint32_t text = aether_bar_text_pixel(x, y, 13, 199, "AETHER", 1);
            if (text) return text;
            if (y >= 204 && y < 217) {
                if (x == 12 || x == AETHER_MENU_RIGHT - 7 || y == 203 || y == 217)
                    return 0xff42657du;
                uint32_t query_pixel = aether_bar_text_pixel(x, y, 17, 207,
                                                             *query ? query : "SEARCH APP",
                                                             *query ? 1u : 1u);
                if (query_pixel) return query_pixel;
                if (*query && x == 18 + (int)aether_menu_query_length(query) * 4 &&
                    y >= 207 && y < 212)
                    return 0xff80d6f4u;
            }
        }
        return color;
    }
    if (y < AETHER_BAR_TOP || y >= 400 || x < 0 || x >= 640) return 0;
    if (y == AETHER_BAR_TOP) return 0xff42657du;
    uint32_t color = 0xff102334u;
    if (x < AETHER_BAR_LAUNCH_WIDTH) {
        if (menu) color = 0xff245574u;
        /* Small geometric A mark. */
        int dx = x - 14, dy = y - 377;
        if (dy >= 0 && dy < 16 && dx >= 0 && dx < 16 &&
            (dx == 7 - dy / 2 || dx == 8 + dy / 2 ||
             (dy == 10 && dx >= 3 && dx <= 12))) return 0xff80d6f4u;
        uint32_t text = aether_bar_text_pixel(x, y, 36, 380, "AETHER", 2);
        if (text) return text;
    }
    int slot = aether_bar_window_at(x, y);
    if (slot >= 0 && (active_mask & (1u << slot))) {
        int left = AETHER_BAR_BUTTON_LEFT + slot * AETHER_BAR_BUTTON_WIDTH;
        if (y >= 375 && y < 396) {
            color = focused == (unsigned)slot ? 0xff245574u :
                    (minimized_mask & (1u << slot)) ? 0xff152a3bu : 0xff1a3549u;
            if ((minimized_mask & (1u << slot)) && y == 395 && x >= left + 6 && x < left + 18)
                return 0xff7893a8u;
            if (focused == (unsigned)slot && y == 395) return 0xff80d6f4u;
            uint32_t text = aether_bar_text_pixel(x, y, left + 6, 380, titles[slot], 2);
            if (text) return text;
        }
    }
    if (x >= AETHER_BAR_CLOCK_LEFT) {
        uint32_t text = aether_bar_text_pixel(x, y, 580, 380, clock, 1);
        if (text) return text;
    }
    return color;
}
#endif
