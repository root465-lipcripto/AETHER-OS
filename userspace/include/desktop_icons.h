#ifndef AETHER_DESKTOP_ICONS_H
#define AETHER_DESKTOP_ICONS_H

#include "window_ui.h"
#include "desktop_icon_art.h"

#define AETHER_DESKTOP_ICON_COUNT AETHER_ICON_ART_COUNT
#define AETHER_DESKTOP_ICON_X 8
#define AETHER_DESKTOP_ICON_WIDTH 40
#define AETHER_DESKTOP_ICON_HEIGHT 42
#define AETHER_DESKTOP_ICON_FRAMES AETHER_ICON_ART_FRAMES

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

/* Frame zero is the resting illustration. Other frames are shown only on hover. */
static inline uint32_t aether_desktop_icon_art(int icon, int x, int y, unsigned frame) {
    if (icon < 0 || icon >= AETHER_ICON_ART_COUNT || x < 0 ||
        x >= AETHER_ICON_ART_WIDTH || y < 0 || y >= AETHER_ICON_ART_HEIGHT)
        return 0;
    if (aether_icon_art_custom(icon)) return aether_icon_custom_pixel(icon, x, y, frame);
    return aether_icon_art_color(aether_icon_art[icon][frame % AETHER_ICON_ART_FRAMES][y][x]);
}

/* Returns zero for transparent pixels. Phase zero is the resting image. */
static inline uint32_t aether_desktop_icon_pixel(int x, int y, int hovered, unsigned phase) {
    int icon = aether_desktop_icon_at(x, y);
    if (icon < 0) return 0;
    int lx = x - AETHER_DESKTOP_ICON_X, ly = y - aether_desktop_icon_y(icon);
    unsigned frame = icon == hovered ? phase : 0;
    uint32_t art = aether_desktop_icon_art(icon, lx - 8, ly - 4, frame);
    if (art) return art;
    static const char *const names[] = {"FILES", "SETTINGS", "EDITOR", "WEB", "TERMINAL", "GAMES"};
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
