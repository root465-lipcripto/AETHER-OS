#ifndef AETHER_HEAP_H
#define AETHER_HEAP_H

#include <stdbool.h>
#include <stdint.h>

bool aether_heap_init(void);
void *aether_heap_alloc(uint64_t size);
void *aether_heap_calloc(uint64_t count, uint64_t size);
bool aether_heap_free(void *pointer);
bool aether_heap_selftest(void);
uint32_t aether_heap_region_count(void);

#endif
