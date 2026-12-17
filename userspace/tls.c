#include "include/aether.h"

extern const unsigned char __aether_tls_start[], __aether_tls_data_end[];
extern const unsigned char __aether_tls_end[], __aether_tls_align[];

/* GCC's x86-64 local-exec model addresses TLS at negative offsets from FS.
   The linker computes those offsets using the aligned PT_TLS memory size. */
int64_t aether_tls_initialize(void) {
    uintptr_t start = (uintptr_t)__aether_tls_start;
    size_t size = (uintptr_t)__aether_tls_end - start;
    if (!size) return 0;
    size_t alignment = (uintptr_t)__aether_tls_align;
    size_t initialized = (uintptr_t)__aether_tls_data_end - start;
    size_t limit = (size_t)AETHER_MEMORY_MAX_PAGES * AETHER_PAGE_SIZE;
    if (!alignment || (alignment & (alignment - 1u)) || alignment > 64u ||
        initialized > size || size > limit - alignment - 16u) return -12;
    size_t rounded = (size + alignment - 1u) & ~(alignment - 1u);
    size_t pages = (rounded + 16u + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE;
    uint8_t *block = aether_memory_map(pages);
    if (!block) return -12;
    const uint8_t *template = __aether_tls_start;
    for (size_t i = 0; i < initialized; ++i) block[i] = template[i];
    /* Anonymous mappings are already zero-filled, including .tbss and padding. */
    uintptr_t base = (uintptr_t)(block + rounded);
    *(uintptr_t *)base = base;
    int64_t result = aether_call2(AETHER_SYS_TLS_SET, base, (uintptr_t)block);
    if (result != 0) (void)aether_memory_unmap(block);
    return result;
}

__attribute__((noreturn)) void aether_thread_start(uint64_t function, uint64_t argument) {
    aether_thread_function entry = (aether_thread_function)(uintptr_t)function;
    if (aether_tls_initialize() != 0) aether_exit(-12);
    aether_exit((int64_t)entry((void *)(uintptr_t)argument));
}
