#ifndef AETHER_KEYBOARD_H
#define AETHER_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

bool aether_keyboard_init(void);
bool aether_keyboard_handle_irq(uint64_t input_owner);
bool aether_keyboard_handle_scancode(uint64_t input_owner, uint8_t scan);
bool aether_keyboard_handle_hid_report(uint64_t input_owner,
                                       const uint8_t *report, uint16_t length);
bool aether_keyboard_try_read_byte(uint64_t input_owner, uint8_t *value);
void aether_keyboard_discard_owner(uint64_t input_owner);
uint64_t aether_keyboard_key_count(void);

#endif
