#ifndef AETHER_STDLIB_H
#define AETHER_STDLIB_H

#include <stddef.h>

/* The AEX runtime allocator is shared by all threads in the address space. */
void *malloc(size_t size);
void free(void *pointer);
void *calloc(size_t count, size_t size);
void *realloc(void *pointer, size_t size);

#endif
