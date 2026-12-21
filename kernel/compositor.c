#include "compositor.h"

static bool valid_extent(uint32_t width, uint32_t height, uint32_t stride) {
    return width != 0 && height != 0 &&
           width <= AETHER_COMPOSITOR_MAX_DIMENSION &&
           height <= AETHER_COMPOSITOR_MAX_DIMENSION &&
           stride >= width && stride <= AETHER_COMPOSITOR_MAX_DIMENSION;
}

static uint32_t blend(uint32_t source, uint32_t destination) {
    uint32_t alpha = source >> 24;
    if (alpha == 255u) return source & UINT32_C(0x00ffffff);
    if (alpha == 0u) return destination & UINT32_C(0x00ffffff);

    uint32_t inverse = 255u - alpha;
    uint32_t red = (((source >> 16) & 0xffu) * alpha +
                    ((destination >> 16) & 0xffu) * inverse + 127u) / 255u;
    uint32_t green = (((source >> 8) & 0xffu) * alpha +
                      ((destination >> 8) & 0xffu) * inverse + 127u) / 255u;
    uint32_t blue = ((source & 0xffu) * alpha +
                     (destination & 0xffu) * inverse + 127u) / 255u;
    return (red << 16) | (green << 8) | blue;
}

bool aether_compositor_render(volatile uint32_t *destination,
                              uint32_t width, uint32_t height,
                              uint32_t stride, uint32_t background,
                              const struct aether_compositor_layer *layers,
                              size_t layer_count) {
    if (!destination || !valid_extent(width, height, stride) ||
        layer_count > AETHER_COMPOSITOR_MAX_LAYERS ||
        (layer_count != 0 && !layers)) return false;

    for (size_t i = 0; i < layer_count; ++i) {
        if (!layers[i].pixels ||
            !valid_extent(layers[i].width, layers[i].height, layers[i].stride))
            return false;
    }

    background &= UINT32_C(0x00ffffff);
    for (uint32_t y = 0; y < height; ++y) {
        volatile uint32_t *row = destination + (size_t)y * stride;
        for (uint32_t x = 0; x < width; ++x) row[x] = background;
    }

    for (size_t i = 0; i < layer_count; ++i) {
        const struct aether_compositor_layer *layer = &layers[i];
        int64_t left = layer->x;
        int64_t top = layer->y;
        int64_t right = left + layer->width;
        int64_t bottom = top + layer->height;
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right > width) right = width;
        if (bottom > height) bottom = height;
        if (left >= right || top >= bottom) continue;

        for (int64_t y = top; y < bottom; ++y) {
            const uint32_t *source = layer->pixels +
                (size_t)(y - layer->y) * layer->stride;
            volatile uint32_t *target = destination + (size_t)y * stride;
            for (int64_t x = left; x < right; ++x) {
                uint32_t source_pixel = source[(size_t)(x - layer->x)];
                target[(size_t)x] = blend(source_pixel, target[(size_t)x]);
            }
        }
    }
    return true;
}

bool aether_compositor_scale(volatile uint32_t *destination, uint32_t width,
                             uint32_t height, uint32_t stride, const uint32_t *source,
                             uint32_t source_width, uint32_t source_height,
                             uint32_t source_stride) {
    if (!destination || !source || !valid_extent(width, height, stride) ||
        !valid_extent(source_width, source_height, source_stride)) return false;
    uint32_t sy = 0, y_error = 0;
    for (uint32_t y = 0; y < height; ++y) {
        volatile uint32_t *out = destination + (size_t)y * stride;
        const uint32_t *row = source + (size_t)sy * source_stride;
        uint32_t sx = 0, x_error = 0;
        for (uint32_t x = 0; x < width; ++x) {
            out[x] = row[sx] & UINT32_C(0x00ffffff);
            x_error += source_width;
            while (x_error >= width) { x_error -= width; ++sx; }
        }
        y_error += source_height;
        while (y_error >= height) { y_error -= height; ++sy; }
    }
    return true;
}

uint32_t aether_compositor_selftest(void) {
    static const uint32_t base_pixels[] = {
        UINT32_C(0xffff0000), UINT32_C(0x800000ff),
        UINT32_C(0x0000ff00), UINT32_C(0xffffffff),
    };
    static const uint32_t top_pixels[] = {
        UINT32_C(0x80ffffff), UINT32_C(0xff00ff00),
    };
    uint32_t output[3u * 5u];
    for (size_t i = 0; i < sizeof(output) / sizeof(output[0]); ++i)
        output[i] = UINT32_C(0xdeadbeef);

    struct aether_compositor_layer layers[2] = {0};
    layers[0].pixels = base_pixels;
    layers[0].width = 2;
    layers[0].height = 2;
    layers[0].stride = 2;
    layers[0].x = -1;
    layers[0].y = 1;
    layers[1].pixels = top_pixels;
    layers[1].width = 2;
    layers[1].height = 1;
    layers[1].stride = 2;
    layers[1].x = 0;
    layers[1].y = 1;
    if (!aether_compositor_render(output, 4, 3, 5,
                                  UINT32_C(0x00102030), layers, 2)) return 1;

    static const uint32_t expected[] = {
        [0] = UINT32_C(0x00102030), [1] = UINT32_C(0x00102030),
        [5] = UINT32_C(0x008488cc), [6] = UINT32_C(0x0000ff00),
        [7] = UINT32_C(0x00102030), [8] = UINT32_C(0x00102030),
        [10] = UINT32_C(0x00ffffff), [11] = UINT32_C(0x00102030),
        [12] = UINT32_C(0x00102030), [13] = UINT32_C(0x00102030),
    };
    static const uint8_t checked[] = {0, 1, 5, 6, 7, 8, 10, 11, 12, 13};
    for (size_t i = 0; i < sizeof(checked) / sizeof(checked[0]); ++i) {
        size_t index = checked[i];
        if (output[index] != expected[index]) return (uint32_t)(20u + index);
    }

    for (size_t y = 0; y < 3; ++y)
        if (output[y * 5u + 4u] != UINT32_C(0xdeadbeef)) return 3;

    uint32_t unchanged[4] = {1, 2, 3, 4};
    struct aether_compositor_layer malformed = layers[0];
    malformed.stride = malformed.width - 1u;
    if (aether_compositor_render(unchanged, 2, 2, 2, 0,
                                 &malformed, 1)) return 4;
    if (unchanged[0] != 1 || unchanged[1] != 2 ||
        unchanged[2] != 3 || unchanged[3] != 4) return 5;
    return 0;
}
