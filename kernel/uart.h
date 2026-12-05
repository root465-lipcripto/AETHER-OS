#ifndef AETHER_UART_H
#define AETHER_UART_H

#include <stdint.h>

void aether_uart_rx_enable(void);
void aether_uart_handle_irq(void);
uint8_t aether_uart_read_byte_blocking(void);
uint64_t aether_uart_rx_byte_count(void);

#endif
