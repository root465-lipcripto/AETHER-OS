#include "rtc.h"
#include "syscall.h"

static bool available;
static uint64_t boot_seconds;
static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static uint8_t reg(uint8_t index) {
    /* The boot CPU owns CMOS access here. Mask NMI during index/data pairs. */
    outb(0x70u,(uint8_t)(0x80u|index));
    return inb(0x71u);
}
bool aether_rtc_init(void) {
    available=false;
    for (unsigned attempt=0; attempt<100000u; ++attempt) {
        if (reg(0x0a)&0x80u) continue;
        if (!(reg(0x0d)&0x80u)) break;
        struct aether_rtc_sample s;
        s.status_b=reg(0x0b);
        s.second=reg(0x00); s.minute=reg(0x02); s.hour=reg(0x04);
        s.day=reg(0x07); s.month=reg(0x08); s.year=reg(0x09);
        if ((reg(0x0a)&0x80u) || reg(0x00)!=s.second || reg(0x0b)!=s.status_b) continue;
        available=aether_rtc_decode(&s,&boot_seconds);
        break;
    }
    /* Restore NMI delivery and leave the seconds register selected. */
    outb(0x70u,0);
    return available;
}
uint64_t aether_rtc_utc(uint64_t elapsed_ticks) {
    if (!available) return 0;
    uint64_t elapsed=elapsed_ticks/AETHER_CLOCK_HZ;
    if (UINT64_MAX-boot_seconds<elapsed) return 0;
    return aether_rtc_format(boot_seconds+elapsed);
}
