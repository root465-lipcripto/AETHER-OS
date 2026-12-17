#ifndef AETHER_RTC_H
#define AETHER_RTC_H
#include <stdbool.h>
#include <stdint.h>

/* CMOS uses a two-digit year. This profile interprets it as 2000–2099. */
struct aether_rtc_sample {
    uint8_t second, minute, hour, day, month, year, status_b;
};
/* Seconds since 2000-01-01 UTC, without leap seconds. */
bool aether_rtc_decode(const struct aether_rtc_sample *sample, uint64_t *seconds);
uint64_t aether_rtc_format(uint64_t seconds);
/* Called once on the bootstrap CPU before interrupts and secondary CPUs start. */
bool aether_rtc_init(void);
/* Returns YYYYMMDDHHMMSS, or zero if the RTC was unavailable. */
uint64_t aether_rtc_utc(uint64_t elapsed_ticks);
#endif
