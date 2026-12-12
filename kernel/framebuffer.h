#ifndef AETHER_FRAMEBUFFER_H
#define AETHER_FRAMEBUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include "boot_info.h"
#include "compositor.h"

bool aether_framebuffer_validate(const struct aether_boot_info *info);
bool aether_framebuffer_init(const struct aether_boot_info *info);
void aether_framebuffer_clear(void);
void aether_framebuffer_write_at(size_t row, size_t column, const char *text);
void aether_framebuffer_console_start(void);
void aether_framebuffer_console_putc(char value);
bool aether_framebuffer_ready(void);
bool aether_framebuffer_compose(const struct aether_compositor_layer *layers,
                                size_t layer_count, uint32_t background);

#endif
