#ifndef AETHER_RANDOM_H
#define AETHER_RANDOM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_RANDOM_MAX 64u
bool aether_random_available(void);
/* Uses the CPU's RDRAND generator. Returns false if unavailable or exhausted. */
bool aether_random_fill(uint8_t *output, size_t length);
#endif
