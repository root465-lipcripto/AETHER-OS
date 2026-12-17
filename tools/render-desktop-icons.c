/* Render the same icon pixels used by the compositor for the artwork preview. */
#include "desktop_icons.h"
#include "desktop_settings.h"
#include <stdio.h>

static uint8_t blend_channel(uint32_t source, uint32_t destination, unsigned shift) {
    uint32_t alpha = source >> 24;
    return (uint8_t)((((source >> shift) & 255u) * alpha +
        ((destination >> shift) & 255u) * (255u - alpha) + 127u) / 255u);
}

int main(int argc, char **argv) {
    if (argc != 3) return 1;
    int active = argv[1][0] == '-' ? -1 : argv[1][0] - '0';
    unsigned frame = 0;
    for (const char *p = argv[2]; *p; ++p) {
        if (*p < '0' || *p > '9' || frame > 32u) return 1;
        frame = frame * 10u + (unsigned)(*p - '0');
    }
    for (int y = 0; y < 170; ++y) {
        for (int x = 0; x < 64; ++x) {
            uint32_t source = aether_desktop_icon_pixel(x, y, active, frame);
            uint32_t background = aether_desktop_theme_color(0);
            uint8_t rgb[] = {blend_channel(source, background, 16),
                blend_channel(source, background, 8), blend_channel(source, background, 0)};
            if (fwrite(rgb, sizeof(rgb), 1, stdout) != 1) return 1;
        }
    }
    return 0;
}
