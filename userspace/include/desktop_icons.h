#ifndef AETHER_DESKTOP_ICONS_H
#define AETHER_DESKTOP_ICONS_H

#include "window_ui.h"

#define AETHER_DESKTOP_ICON_COUNT 3
#define AETHER_DESKTOP_ICON_X 8
#define AETHER_DESKTOP_ICON_WIDTH 40
#define AETHER_DESKTOP_ICON_HEIGHT 42
#define AETHER_DESKTOP_ICON_FRAMES 4u
#define AETHER_DESKTOP_ICON_FRAME_TICKS 25u

static inline int aether_desktop_icon_y(int icon) { return 16 + icon * 54; }
static inline int aether_desktop_icon_at(int x, int y) {
    if (x < AETHER_DESKTOP_ICON_X || x >= AETHER_DESKTOP_ICON_X + AETHER_DESKTOP_ICON_WIDTH)
        return -1;
    for (int i = 0; i < AETHER_DESKTOP_ICON_COUNT; ++i) {
        int top = aether_desktop_icon_y(i);
        if (y >= top && y < top + AETHER_DESKTOP_ICON_HEIGHT) return i;
    }
    return -1;
}

/* Original 24x20 pixel illustrations. The surrounding label stays still. */
static inline uint32_t aether_desktop_icon_art(int icon, int x, int y, unsigned phase) {
    const uint32_t outline = UINT32_C(0xff101923);
    if (x < 0 || x >= 24 || y < 0 || y >= 20) return 0;
    uint32_t color = 0;
    if (icon == 0) {
        if ((x >= 2 && x <= 12 && y >= 3 && y <= 7) ||
            (x >= 1 && x <= 22 && y >= 6 && y <= 17)) {
            color = UINT32_C(0xffd39b39);
            if (x == 1 || x == 22 || y == 17 || (y == 3 && x <= 12) ||
                (y == 6 && x > 12) || (x == 2 && y < 7)) color = outline;
            else if (y == 8 || (y == 4 && x < 11)) color = UINT32_C(0xffffd879);
        }
    } else if (icon == 1) {
        int dx = x - 11, dy = y - 9, d = dx * dx + dy * dy;
        bool tooth = (dx >= -2 && dx <= 2 && dy >= -9 && dy <= 9) ||
                     (dy >= -2 && dy <= 2 && dx >= -9 && dx <= 9);
        if ((d <= 65 || tooth) && d >= 8) {
            color = d >= 50 || d <= 15 ? outline : UINT32_C(0xff82b8d9);
            if (d > 15 && d < 50 && dy < 0) color = UINT32_C(0xffb4ddf0);
        }
    } else if (icon == 2) {
        if (x >= 5 && x <= 18 && y >= 1 && y <= 18 && !(x > 13 && y < x - 12)) {
            color = UINT32_C(0xffdce7ef);
            if (x == 5 || x == 18 || y == 1 || y == 18) color = outline;
            else if (y < 7 && x >= 13) color = UINT32_C(0xff8fa3b8);
            else if ((y == 9 || y == 12 || y == 15) && x >= 8 && x <= 15)
                color = UINT32_C(0xff486a87);
        }
    }
    if (color && color != outline && phase && x == (int)(3 + phase * 5) && y == 7)
        color = UINT32_C(0xffffffff);
    return color;
}

/* Returns zero for transparent pixels. Phase zero is the resting image. */
static inline uint32_t aether_desktop_icon_pixel(int x, int y, int hovered, unsigned phase) {
    int icon = aether_desktop_icon_at(x, y);
    if (icon < 0) return 0;
    int lx = x - AETHER_DESKTOP_ICON_X, ly = y - aether_desktop_icon_y(icon);
    unsigned frame = icon == hovered ? phase : 0;
    static const int lift[AETHER_DESKTOP_ICON_FRAMES] = {0, 1, 2, 1};
    frame %= AETHER_DESKTOP_ICON_FRAMES;
    uint32_t art = aether_desktop_icon_art(icon, lx - 8, ly - 4 + lift[frame], frame);
    if (art) return art;
    static const char *const names[] = {"FILES", "SETTINGS", "EDITOR"};
    const char *name = names[icon];
    int count = 0;
    while (name[count]) ++count;
    int text_x = (AETHER_DESKTOP_ICON_WIDTH - (count * 4 - 1)) / 2;
    if (ly >= 29 && ly < 34 && lx >= text_x) {
        int column = (lx - text_x) / 4, bit = (lx - text_x) % 4;
        if (column < count && bit < 3) {
            uint8_t rows[5];
            aether_window_ui_glyph(name[column], rows);
            if (rows[ly - 29] & (1u << (2 - bit))) return UINT32_C(0xffd8e3ef);
        }
    }
    if (icon == hovered && (lx == 0 || lx == AETHER_DESKTOP_ICON_WIDTH - 1 ||
                            ly == 0 || ly == AETHER_DESKTOP_ICON_HEIGHT - 1))
        return UINT32_C(0xff64b5ff);
    return 0;
}
#endif
