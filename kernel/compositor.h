#ifndef AETHER_COMPOSITOR_H
#define AETHER_COMPOSITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_COMPOSITOR_MAX_DIMENSION 8192u
#define AETHER_COMPOSITOR_MAX_LAYERS 8u

/* Source pixels are straight-alpha 0xAARRGGBB; output drops alpha. */
struct aether_compositor_layer {
    const uint32_t *pixels;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    int32_t x;
    int32_t y;
};

/* Renders a background followed by ordered, clipped ARGB layers. */
bool aether_compositor_render(volatile uint32_t *destination,
                              uint32_t width, uint32_t height,
                              uint32_t stride, uint32_t background,
                              const struct aether_compositor_layer *layers,
                              size_t layer_count);

/* Nearest-neighbor scaling of a composed RGB image into a padded destination. */
bool aether_compositor_scale(volatile uint32_t *destination, uint32_t width,
                             uint32_t height, uint32_t stride, const uint32_t *source,
                             uint32_t source_width, uint32_t source_height,
                             uint32_t source_stride);
uint32_t aether_compositor_selftest(void);

#endif
