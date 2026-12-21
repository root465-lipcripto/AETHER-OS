#ifndef AETHER_DESKTOP_WALLPAPER_H
#define AETHER_DESKTOP_WALLPAPER_H
#include <stdint.h>

/* AWP2 contains a 256-entry RGB palette followed by one index per pixel. */
#define AETHER_WALLPAPER_WIDTH 640u
#define AETHER_WALLPAPER_HEIGHT 400u
#define AETHER_WALLPAPER_PALETTE_BYTES (256u * 3u)
extern const uint8_t aether_wallpaper_data[];
__asm__(".pushsection .data.aether_wallpaper,\"aw\",@progbits\n"
        ".balign 16\n"
        ".global aether_wallpaper_data\n"
        "aether_wallpaper_data:\n"
        ".incbin \"assets/desktop/iceberg.awp\"\n"
        ".popsection\n");

static inline uint32_t aether_wallpaper_pixel(unsigned x, unsigned y) {
    if (x >= AETHER_WALLPAPER_WIDTH || y >= AETHER_WALLPAPER_HEIGHT) return 0;
    const uint8_t *indices = aether_wallpaper_data + 4u + AETHER_WALLPAPER_PALETTE_BYTES;
    unsigned index = indices[y * AETHER_WALLPAPER_WIDTH + x];
    const uint8_t *rgb = aether_wallpaper_data + 4u + index * 3u;
    return UINT32_C(0xff000000) | ((uint32_t)rgb[0] << 16) |
           ((uint32_t)rgb[1] << 8) | rgb[2];
}
#endif
