#ifndef AETHER_KEYBOARD_H
#define AETHER_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

bool aether_keyboard_init(void);
bool aether_keyboard_handle_irq(void);
bool aether_keyboard_try_read_byte(uint8_t *value);
uint64_t aether_keyboard_key_count(void);

#endif
