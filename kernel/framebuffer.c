#include "framebuffer.h"
#include "vm.h"
#include <stdint.h>

#define FB_MAX_DIMENSION 8192u
#define FB_BYTES_PER_PIXEL 4u
#define FB_MARGIN_X 32u
#define FB_MARGIN_Y 28u
#define FB_CELL_WIDTH 12u
#define FB_CELL_HEIGHT 18u
#define FB_GLYPH_SCALE 2u
#define FB_CONSOLE_TOP 100u
#define FB_CONSOLE_MARGIN_BOTTOM 20u

static volatile uint32_t *pixels;
static uint32_t width;
static uint32_t height;
static uint32_t stride;
static uint32_t pixel_format;
static bool ready;
static bool console_ready;
static size_t console_column;
static size_t console_row;
static size_t console_columns;
static size_t console_rows;
static uint32_t console_foreground;
static uint32_t console_background;
static uint32_t ansi_parameters[8];
static size_t ansi_parameter_count;
static uint32_t ansi_parameter_value;
static uint8_t ansi_state;
static bool ansi_has_digit;
static bool cursor_drawn;

static const uint8_t font[37][7] = {
    {0,0,0,0,0,0,0},
    {14,17,17,31,17,17,17}, /* A */
    {30,17,17,30,17,17,30},
    {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},
    {31,16,16,30,16,16,31},
    {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},
    {17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12},
    {17,18,20,24,20,18,17},
    {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},
    {17,25,21,19,17,17,17},
    {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13},
    {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},
    {31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},
    {17,17,17,21,21,21,10},
    {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},
    {31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14}, /* 0 */
    {4,12,4,4,4,4,14},
    {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2},
    {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},
    {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},
};

static const uint8_t *glyph_for(char value) {
    static const uint8_t dash[7] = {0,0,0,31,0,0,0};
    static const uint8_t dot[7] = {0,0,0,0,0,4,4};
    static const uint8_t comma[7] = {0,0,0,0,0,4,8};
    static const uint8_t colon[7] = {0,4,4,0,4,4,0};
    static const uint8_t slash[7] = {1,2,2,4,8,8,16};
    static const uint8_t pipe[7] = {4,4,4,4,4,4,4};
    static const uint8_t greater[7] = {16,8,4,2,4,8,16};
    static const uint8_t space[7] = {0,0,0,0,0,0,0};
    static const uint8_t unknown[7] = {31,17,2,4,4,0,4};
    if (value >= 'a' && value <= 'z') value = (char)(value - 'a' + 'A');
    if (value >= 'A' && value <= 'Z') return font[(unsigned)(value - 'A') + 1u];
    if (value >= '0' && value <= '9') return font[27u + (unsigned)(value - '0')];
    switch (value) {
    case ' ': return space;
    case '-': return dash;
    case '.': return dot;
    case ',': return comma;
    case ':': return colon;
    case '/': return slash;
    case '|': return pipe;
    case '>': return greater;
    default: return unknown;
    }
}

bool aether_framebuffer_validate(const struct aether_boot_info *info) {
    if (!info || info->magic != AETHER_BOOT_INFO_MAGIC ||
        info->version != AETHER_BOOT_INFO_VERSION ||
        info->size < sizeof(*info) ||
        (info->firmware_type != AETHER_FIRMWARE_UEFI &&
         !(info->firmware_type == AETHER_FIRMWARE_BIOS &&
           (info->boot_device_flags & AETHER_BOOT_HAS_VBE))) ||
        info->framebuffer_address == 0 || info->framebuffer_size == 0 ||
        info->framebuffer_width == 0 || info->framebuffer_height == 0 ||
        info->framebuffer_width > FB_MAX_DIMENSION ||
        info->framebuffer_height > FB_MAX_DIMENSION ||
        info->framebuffer_pixels_per_scanline < info->framebuffer_width ||
        info->framebuffer_pixels_per_scanline > FB_MAX_DIMENSION ||
        (info->framebuffer_pixel_format != AETHER_FRAMEBUFFER_PIXEL_RGBX8 &&
         info->framebuffer_pixel_format != AETHER_FRAMEBUFFER_PIXEL_BGRX8) ||
        (info->framebuffer_address & (AETHER_VM_PAGE_SIZE - 1u)) != 0 ||
        info->framebuffer_address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        info->framebuffer_size > AETHER_VM_DIRECT_MAP_LIMIT - info->framebuffer_address)
        return false;
    uint64_t row_bytes = (uint64_t)info->framebuffer_pixels_per_scanline *
                         FB_BYTES_PER_PIXEL;
    if (info->framebuffer_height > UINT64_MAX / row_bytes) return false;
    uint64_t required = row_bytes * info->framebuffer_height;
    return required <= info->framebuffer_size;
}

bool aether_framebuffer_init(const struct aether_boot_info *info) {
    ready = false;
    console_ready = false;
    if (!aether_framebuffer_validate(info)) return false;
    pixels = (volatile uint32_t *)(uintptr_t)info->framebuffer_address;
    width = info->framebuffer_width;
    height = info->framebuffer_height;
    stride = info->framebuffer_pixels_per_scanline;
    pixel_format = info->framebuffer_pixel_format;
    ready = true;
    return true;
}

static uint32_t color(uint8_t red, uint8_t green, uint8_t blue) {
    if (pixel_format == AETHER_FRAMEBUFFER_PIXEL_RGBX8)
        return ((uint32_t)blue << 16) | ((uint32_t)green << 8) | red;
    return ((uint32_t)red << 16) | ((uint32_t)green << 8) | blue;
}

static void fill_rect(uint32_t x, uint32_t y, uint32_t rect_width,
                      uint32_t rect_height, uint32_t value) {
    if (!ready || x >= width || y >= height) return;
    if (rect_width > width - x) rect_width = width - x;
    if (rect_height > height - y) rect_height = height - y;
    for (uint32_t row = 0; row < rect_height; ++row) {
        volatile uint32_t *line = pixels + (uint64_t)(y + row) * stride + x;
        for (uint32_t column = 0; column < rect_width; ++column)
            line[column] = value;
    }
}

static void draw_console_cell(size_t column, size_t row, char value) {
    uint32_t x = FB_MARGIN_X + (uint32_t)(column * FB_CELL_WIDTH);
    uint32_t y = FB_CONSOLE_TOP + (uint32_t)(row * FB_CELL_HEIGHT);
    fill_rect(x, y, FB_CELL_WIDTH, FB_CELL_HEIGHT, console_background);
    const uint8_t *glyph = glyph_for(value);
    for (uint32_t glyph_y = 0; glyph_y < 7u; ++glyph_y) {
        for (uint32_t glyph_x = 0; glyph_x < 5u; ++glyph_x) {
            if ((glyph[glyph_y] & (1u << (4u - glyph_x))) == 0) continue;
            fill_rect(x + glyph_x * FB_GLYPH_SCALE,
                      y + glyph_y * FB_GLYPH_SCALE,
                      FB_GLYPH_SCALE, FB_GLYPH_SCALE, console_foreground);
        }
    }
}

static void console_cursor_hide(void) {
    if (!cursor_drawn) return;
    draw_console_cell(console_column, console_row, ' ');
    cursor_drawn = false;
}

static void console_cursor_show(void) {
    if (!console_ready || console_rows == 0 || console_columns == 0) return;
    uint32_t x = FB_MARGIN_X + (uint32_t)(console_column * FB_CELL_WIDTH);
    uint32_t y = FB_CONSOLE_TOP + (uint32_t)(console_row * FB_CELL_HEIGHT);
    fill_rect(x, y + FB_CELL_HEIGHT - 3u, FB_CELL_WIDTH - 2u, 2u,
              color(47, 212, 194));
    cursor_drawn = true;
}

static uint32_t ansi_color(uint32_t index) {
    static const uint8_t palette[16][3] = {
        {12,19,31}, {205,49,49}, {13,188,121}, {229,229,16},
        {36,114,200}, {188,63,188}, {17,168,205}, {229,229,229},
        {102,102,102}, {241,76,76}, {35,209,139}, {245,245,67},
        {59,142,234}, {214,112,214}, {41,184,219}, {255,255,255},
    };
    if (index >= 16u) return console_foreground;
    return color(palette[index][0], palette[index][1], palette[index][2]);
}

static void apply_ansi_sgr(void) {
    for (size_t i = 0; i < ansi_parameter_count; ++i) {
        uint32_t value = ansi_parameters[i];
        if (value == 0u) {
            console_foreground = color(225, 235, 241);
            console_background = color(12, 19, 31);
        } else if (value == 39u) {
            console_foreground = color(225, 235, 241);
        } else if (value == 49u) {
            console_background = color(12, 19, 31);
        } else if (value >= 30u && value <= 37u) {
            console_foreground = ansi_color(value - 30u);
        } else if (value >= 90u && value <= 97u) {
            console_foreground = ansi_color(value - 90u + 8u);
        } else if (value >= 40u && value <= 47u) {
            console_background = ansi_color(value - 40u);
        } else if (value >= 100u && value <= 107u) {
            console_background = ansi_color(value - 100u + 8u);
        }
    }
}

static bool consume_ansi(char value) {
    if (ansi_state == 0u) {
        if ((unsigned char)value != 0x1bu) return false;
        console_cursor_hide();
        ansi_state = 1u;
        return true;
    }
    if (ansi_state == 1u) {
        if (value == '[') {
            ansi_state = 2u;
            ansi_parameter_count = 0;
            ansi_parameter_value = 0;
            ansi_has_digit = false;
        } else {
            ansi_state = 0;
            console_cursor_show();
        }
        return true;
    }
    if (value >= '0' && value <= '9') {
        uint32_t digit = (uint32_t)(value - '0');
        if (ansi_parameter_value <= 999u)
            ansi_parameter_value = ansi_parameter_value * 10u + digit;
        ansi_has_digit = true;
        return true;
    }
    if (value == ';' || value == 'm') {
        if (ansi_parameter_count < sizeof(ansi_parameters) / sizeof(ansi_parameters[0]))
            ansi_parameters[ansi_parameter_count++] = ansi_has_digit ? ansi_parameter_value : 0u;
        ansi_parameter_value = 0;
        ansi_has_digit = false;
        if (value == 'm') {
            apply_ansi_sgr();
            ansi_state = 0;
            console_cursor_show();
        }
        return true;
    }
    ansi_state = 0;
    console_cursor_show();
    return true;
}

static void console_scroll(void) {
    if (!console_ready || console_rows == 0) return;
    uint32_t left = FB_MARGIN_X;
    uint32_t right = width > FB_MARGIN_X ? width - FB_MARGIN_X : width;
    uint32_t bottom = FB_CONSOLE_TOP + (uint32_t)(console_rows * FB_CELL_HEIGHT);
    for (uint32_t y = FB_CONSOLE_TOP; y + FB_CELL_HEIGHT < bottom; ++y) {
        volatile uint32_t *destination = pixels + (uint64_t)y * stride + left;
        volatile uint32_t *source = pixels + (uint64_t)(y + FB_CELL_HEIGHT) * stride + left;
        for (uint32_t x = left; x < right; ++x)
            destination[x - left] = source[x - left];
    }
    fill_rect(left, bottom - FB_CELL_HEIGHT, right - left, FB_CELL_HEIGHT,
              color(12, 19, 31));
    console_row = console_rows - 1u;
}

static void console_advance_row(void) {
    console_column = 0;
    if (++console_row >= console_rows) console_scroll();
}

void aether_framebuffer_console_start(void) {
    console_ready = false;
    cursor_drawn = false;
    if (!ready || width <= 2u * FB_MARGIN_X || height <= FB_CONSOLE_TOP +
        FB_CONSOLE_MARGIN_BOTTOM) return;
    fill_rect(0, 0, width, height, color(12, 19, 31));
    fill_rect(0, 0, width, 8, color(47, 212, 194));
    fill_rect(FB_MARGIN_X, 80u, width - 2u * FB_MARGIN_X, 2u,
              color(47, 212, 194));
    const char *title = "AETHER OS / CONSOLE";
    uint32_t title_x = FB_MARGIN_X;
    uint32_t title_y = 28u;
    while (*title && title_x + FB_CELL_WIDTH <= width - FB_MARGIN_X) {
        const uint8_t *glyph = glyph_for(*title++);
        for (uint32_t gy = 0; gy < 7u; ++gy) {
            for (uint32_t gx = 0; gx < 5u; ++gx) {
                if ((glyph[gy] & (1u << (4u - gx))) == 0) continue;
                fill_rect(title_x + gx * FB_GLYPH_SCALE,
                          title_y + gy * FB_GLYPH_SCALE,
                          FB_GLYPH_SCALE, FB_GLYPH_SCALE, color(47, 212, 194));
            }
        }
        title_x += FB_CELL_WIDTH;
    }
    console_columns = (width - 2u * FB_MARGIN_X) / FB_CELL_WIDTH;
    console_rows = (height - FB_CONSOLE_TOP - FB_CONSOLE_MARGIN_BOTTOM) /
                   FB_CELL_HEIGHT;
    if (console_columns == 0 || console_rows == 0) return;
    console_column = 0;
    console_row = 0;
    console_foreground = color(225, 235, 241);
    console_background = color(12, 19, 31);
    ansi_state = 0;
    ansi_parameter_count = 0;
    console_ready = true;
    console_cursor_show();
}

void aether_framebuffer_console_putc(char value) {
    if (!console_ready) return;
    if (consume_ansi(value)) return;
    console_cursor_hide();
    if (value == '\r') {
        console_column = 0;
    } else if (value == '\n') {
        console_advance_row();
    } else if (value == '\b') {
        if (console_column != 0) --console_column;
        else if (console_row != 0) {
            --console_row;
            console_column = console_columns - 1u;
        }
        draw_console_cell(console_column, console_row, ' ');
    } else if (value == '\t') {
        size_t stop = (console_column + 4u) & ~(size_t)3u;
        do {
            aether_framebuffer_console_putc(' ');
        } while (console_column != 0 && console_column < stop);
        return;
    } else if ((unsigned char)value >= 0x20u && (unsigned char)value != 0x7fu) {
        draw_console_cell(console_column, console_row, value);
        if (++console_column >= console_columns) console_advance_row();
    }
    console_cursor_show();
}

void aether_framebuffer_clear(void) {
    if (!ready) return;
    fill_rect(0, 0, width, height, color(12, 19, 31));
    fill_rect(0, 0, width, 8, color(47, 212, 194));
    fill_rect(FB_MARGIN_X, FB_MARGIN_Y + 60u, width - 2u * FB_MARGIN_X,
              2u, color(47, 212, 194));
}

void aether_framebuffer_write_at(size_t row, size_t column, const char *text) {
    if (!ready || !text || row > UINT32_MAX || column > UINT32_MAX) return;
    uint64_t x = FB_MARGIN_X + (uint64_t)column * FB_CELL_WIDTH;
    uint64_t y = FB_MARGIN_Y + (uint64_t)row * FB_CELL_HEIGHT;
    if (x >= width || y >= height) return;
    uint32_t foreground = row == 2u ? color(47, 212, 194) : color(225, 235, 241);
    while (*text && x + 10u <= width) {
        const uint8_t *glyph = glyph_for(*text++);
        for (uint32_t glyph_y = 0; glyph_y < 7u; ++glyph_y) {
            for (uint32_t glyph_x = 0; glyph_x < 5u; ++glyph_x) {
                if ((glyph[glyph_y] & (1u << (4u - glyph_x))) == 0) continue;
                fill_rect((uint32_t)x + glyph_x * FB_GLYPH_SCALE,
                          (uint32_t)y + glyph_y * FB_GLYPH_SCALE,
                          FB_GLYPH_SCALE, FB_GLYPH_SCALE, foreground);
            }
        }
        x += FB_CELL_WIDTH;
    }
}

bool aether_framebuffer_ready(void) {
    return ready;
}

bool aether_framebuffer_compose(const struct aether_compositor_layer *layers,
                                size_t layer_count, uint32_t background) {
    if (!ready || !aether_compositor_render(pixels, width, height, stride,
                                           background, layers, layer_count))
        return false;
    /* Surface composition owns the framebuffer until the console is started
       again. Serial console output must not paint over the graphics. */
    console_ready = false;
    cursor_drawn = false;
    if (pixel_format == AETHER_FRAMEBUFFER_PIXEL_RGBX8) {
        for (uint32_t y = 0; y < height; ++y) {
            volatile uint32_t *row = pixels + (uint64_t)y * stride;
            for (uint32_t x = 0; x < width; ++x) {
                uint32_t value = row[x];
                row[x] = ((value & 0x000000ffu) << 16) |
                         (value & 0x0000ff00u) |
                         ((value & 0x00ff0000u) >> 16);
            }
        }
    }
    return true;
}

/* The desktop uses a fixed logical surface. Compose overlays in that same
   coordinate space before scaling the result to the firmware framebuffer. */
bool aether_framebuffer_compose_fullscreen(const struct aether_compositor_layer *layers,
                                           size_t layer_count, uint32_t background) {
    static uint32_t logical[640u * 400u];
    if (!ready || !aether_compositor_render(logical, 640, 400, 640,
                                             background, layers, layer_count) ||
        !aether_compositor_scale(pixels, width, height, stride, logical, 640, 400, 640))
        return false;
    console_ready = false;
    cursor_drawn = false;
    if (pixel_format == AETHER_FRAMEBUFFER_PIXEL_RGBX8) {
        for (uint32_t y = 0; y < height; ++y) {
            volatile uint32_t *row = pixels + (uint64_t)y * stride;
            for (uint32_t x = 0; x < width; ++x) {
                uint32_t value = row[x];
                row[x] = ((value & 0x000000ffu) << 16) |
                         (value & 0x0000ff00u) | ((value & 0x00ff0000u) >> 16);
            }
        }
    }
    return true;
}

/* Present an opaque 640x400 desktop damage rectangle directly to the GOP/VBE.
   Ceiling the boundaries preserves the nearest-neighbor mapping at any size. */
bool aether_framebuffer_present_desktop(const uint32_t *source, uint32_t left,
                                        uint32_t top, uint32_t right, uint32_t bottom) {
    if (!ready || !source || left >= right || top >= bottom ||
        right > 640 || bottom > 400) return false;
    uint32_t x0 = (left * width + 639u) / 640u;
    uint32_t x1 = (right * width + 639u) / 640u;
    uint32_t y0 = (top * height + 399u) / 400u;
    uint32_t y1 = (bottom * height + 399u) / 400u;
    for (uint32_t y = y0; y < y1; ++y) {
        volatile uint32_t *out = pixels + (uint64_t)y * stride;
        const uint32_t *row = source + (uint64_t)(y * 400u / height) * 640u;
        uint32_t sx = x0 * 640u / width, error = x0 * 640u % width;
        for (uint32_t x = x0; x < x1; ++x) {
            uint32_t value = row[sx] & 0x00ffffffu;
            if (pixel_format == AETHER_FRAMEBUFFER_PIXEL_RGBX8)
                value = ((value & 0xffu) << 16) | (value & 0xff00u) |
                        ((value >> 16) & 0xffu);
            out[x] = value;
            error += 640u;
            while (error >= width) { error -= width; ++sx; }
        }
    }
    console_ready = false;
    cursor_drawn = false;
    return true;
}
