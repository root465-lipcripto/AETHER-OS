#ifndef AETHER_LAPIC_H
#define AETHER_LAPIC_H
#include <stdbool.h>
#include <stdint.h>
#define AETHER_LAPIC_TIMER_VECTOR 48u
#define AETHER_LAPIC_SPURIOUS_VECTOR 255u
/* Called with interrupts disabled after legacy PIC/PIT setup. */
bool aether_lapic_timer_init(uint64_t physical_address);
bool aether_lapic_timer_active(void);
uint32_t aether_lapic_timer_period(void);
uint8_t aether_lapic_id(void);
void aether_lapic_eoi(void);
#endif
