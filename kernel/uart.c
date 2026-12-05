#include <stdint.h>
#include "uart.h"

#define UART_COM1 0x3f8u
#define UART_RX_CAPACITY 256u
#define UART_RX_MASK (UART_RX_CAPACITY - 1u)

static volatile uint8_t rx_bytes[UART_RX_CAPACITY];
static volatile uint16_t rx_head;
static volatile uint16_t rx_tail;
static volatile uint64_t rx_byte_count;

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void aether_uart_rx_enable(void) {
    rx_head = 0;
    rx_tail = 0;
    rx_byte_count = 0;
    (void)inb(UART_COM1 + 5u); /* Clear stale line status. */
    (void)inb(UART_COM1 + 6u); /* Clear stale modem status. */
    outb(UART_COM1 + 1u, 0x01u); /* Receive-data-available interrupt. */
}

bool aether_uart_handle_irq(void) {
    bool received = false;
    for (uint32_t service = 0; service < 64u; ++service) {
        uint8_t identification = inb(UART_COM1 + 2u);
        if ((identification & 0x01u) != 0u) return received;

        switch (identification & 0x0eu) {
        case 0x04u: /* Received data available. */
        case 0x0cu: /* Character timeout. */
        case 0x06u: /* Line status; drain data too if present. */
            while ((inb(UART_COM1 + 5u) & 0x01u) != 0u) {
                uint8_t value = inb(UART_COM1);
                uint16_t head = rx_head;
                uint16_t next = (uint16_t)((head + 1u) & UART_RX_MASK);
                if (next != rx_tail) {
                    rx_bytes[head] = value;
                    rx_head = next;
                    ++rx_byte_count;
                    received = true;
                }
            }
            break;
        case 0x00u: /* Modem status. */
            (void)inb(UART_COM1 + 6u);
            break;
        case 0x02u: /* THRE should be disabled, but clear it defensively. */
            (void)inb(UART_COM1 + 5u);
            outb(UART_COM1 + 1u, 0x01u);
            break;
        default:
            (void)inb(UART_COM1 + 5u);
            break;
        }
    }
    return received;
}

bool aether_uart_try_read_byte(uint8_t *value) {
    if (!value || rx_tail == rx_head) return false;
    uint16_t tail = rx_tail;
    *value = rx_bytes[tail];
    rx_tail = (uint16_t)((tail + 1u) & UART_RX_MASK);
    return true;
}

uint64_t aether_uart_rx_byte_count(void) {
    return rx_byte_count;
}
