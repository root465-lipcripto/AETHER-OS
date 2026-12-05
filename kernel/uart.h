#ifndef AETHER_UART_H
#define AETHER_UART_H

#include <stdbool.h>
#include <stdint.h>

void aether_uart_rx_enable(void);
bool aether_uart_handle_irq(void);
bool aether_uart_try_read_byte(uint8_t *value);
uint64_t aether_uart_rx_byte_count(void);

#endif
