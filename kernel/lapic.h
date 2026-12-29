#ifndef AETHER_LAPIC_H
#define AETHER_LAPIC_H
#include <stdbool.h>
#include <stdint.h>
#define AETHER_LAPIC_TIMER_VECTOR 48u
#define AETHER_VIRTIO_NET_VECTOR 96u
#define AETHER_VIRTIO_BLK_VECTOR 97u
#define AETHER_NVME_VECTOR 98u
#define AETHER_XHCI_VECTOR 99u
#define AETHER_LAPIC_SPURIOUS_VECTOR 255u
/* Called with interrupts disabled after legacy PIC/PIT setup. */
bool aether_lapic_timer_init(uint64_t physical_address);
bool aether_lapic_timer_active(void);
uint32_t aether_lapic_timer_period(void);
uint8_t aether_lapic_id(void);
void aether_lapic_eoi(void);
/* BSP only, with interrupts disabled. Uses PIT channel 2 for bounded delays. */
bool aether_lapic_send_init(uint8_t destination);
bool aether_lapic_send_startup(uint8_t destination, uint8_t vector);
/* Called with local interrupts disabled. */
bool aether_lapic_send_fixed(uint8_t destination, uint8_t vector);
bool aether_lapic_delay_us(uint32_t microseconds);
/* Called on an AP with interrupts disabled and its own IDT installed. */
bool aether_lapic_secondary_timer_init(void);
#endif
