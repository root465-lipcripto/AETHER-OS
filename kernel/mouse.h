#ifndef AETHER_MOUSE_H
#define AETHER_MOUSE_H

#include <stdbool.h>
#include <stdint.h>
#include "syscall.h"

bool aether_mouse_init(void);
bool aether_mouse_handle_irq(uint64_t input_owner);
bool aether_mouse_handle_ps2_packet(uint64_t input_owner,
                                    const uint8_t *packet, uint8_t length);
bool aether_mouse_handle_hid_report(uint64_t input_owner,
                                    const uint8_t *report, uint16_t length);
bool aether_mouse_try_read_event(uint64_t input_owner,
                                 struct aether_mouse_event *event);
void aether_mouse_discard_owner(uint64_t input_owner);
uint64_t aether_mouse_packet_count(void);
uint8_t aether_mouse_packet_size(void);

#endif
