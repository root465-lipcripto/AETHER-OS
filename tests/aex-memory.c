#include "include/aether.h"
#include "include/stdlib.h"

#define ROOT_EXIT UINT64_C(0x4145582d52554e31)
static unsigned ready, go;
static uint8_t *shared;

static uint64_t write_shared(void *argument) {
    if (argument != shared) return 1;
    shared[0] = 0x5a;
    shared[4096] = 0xa5;
    return 0;
}

static uint64_t guard_fault(void *argument) {
    volatile uint8_t *guard = (volatile uint8_t *)argument;
    *guard = 1;
    return 1;
}

static uint64_t read_after_unmap(void *argument) {
    volatile uint8_t *page = (volatile uint8_t *)argument;
    if (*page != 0x5a) return 1;
    __atomic_store_n(&ready, 1u, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&go, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
    return *page;
}

static uint64_t stress(void *argument) {
    unsigned id = (unsigned)(uintptr_t)argument;
    __atomic_add_fetch(&ready, 1u, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&go, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
    for (unsigned round = 0; round < 100; ++round) {
        size_t size = 17u + ((round * 37u + id * 19u) % 1024u);
        uint8_t *a = malloc(size), *b = calloc(13, 7);
        if (!a || !b || ((uintptr_t)a & 15u) || ((uintptr_t)b & 15u)) return 1;
        for (size_t i = 0; i < 91; ++i) if (b[i]) return 2;
        for (size_t i = 0; i < size; ++i) a[i] = (uint8_t)(id + i);
        uint8_t *grown = realloc(a, size + 128u);
        if (!grown) return 3;
        for (size_t i = 0; i < size; ++i)
            if (grown[i] != (uint8_t)(id + i)) return 4;
        free(b);
        free(grown);
    }
    return 0;
}

static uint64_t fail(void) {
    aether_write("AETHER USER TEST FAILED\n", sizeof("AETHER USER TEST FAILED\n") - 1);
    return 1;
}

uint64_t aether_main(void) {
    if (aether_call1(AETHER_SYS_MEMORY_MAP, 0) != -22 ||
        aether_call1(AETHER_SYS_MEMORY_MAP, AETHER_MEMORY_MAX_PAGES + 1u) != -22 ||
        aether_call1(AETHER_SYS_MEMORY_UNMAP, 0) != -22) return fail();
    int64_t maps[AETHER_MEMORY_MAX_MAPPINGS];
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS; ++i) {
        maps[i] = aether_call1(AETHER_SYS_MEMORY_MAP, 1);
        if (maps[i] <= 0 || (maps[i] & 4095)) return fail();
        uint8_t *page = (uint8_t *)(uintptr_t)maps[i];
        for (unsigned j = 0; j < 4096; ++j) if (page[j]) return fail();
        page[0] = 0xa5;
    }
    if (aether_call1(AETHER_SYS_MEMORY_MAP, 1) != -11 ||
        aether_call1(AETHER_SYS_MEMORY_UNMAP, (uint64_t)maps[0] + 1u) != -22)
        return fail();
    int64_t fault = aether_thread_create(guard_fault,
        (void *)(uintptr_t)((uint64_t)maps[0] - 4096u), 1);
    if (fault <= 0 || (uint64_t)aether_thread_join((uint64_t)fault) !=
                       UINT64_C(0xffff00000000000e)) return fail();
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS; ++i)
        if (aether_call1(AETHER_SYS_MEMORY_UNMAP, (uint64_t)maps[i]) != 0) return fail();
    int64_t two = aether_call1(AETHER_SYS_MEMORY_MAP, 32);
    if (two <= 0) return fail();
    shared = (uint8_t *)(uintptr_t)two;
    int64_t writer = aether_thread_create(write_shared, shared, 1);
    if (writer <= 0 || aether_thread_join((uint64_t)writer) != 0 ||
        shared[0] != 0x5a || shared[4096] != 0xa5) return fail();
    int64_t reader = aether_thread_create(read_after_unmap, shared, 1);
    if (reader <= 0) return fail();
    while (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    if (aether_memory_unmap(shared) != 0) return fail();
    __atomic_store_n(&go, 1u, __ATOMIC_RELEASE);
    if ((uint64_t)aether_thread_join((uint64_t)reader) != UINT64_C(0xffff00000000000e))
        return fail();
    __atomic_store_n(&ready, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&go, 0u, __ATOMIC_RELAXED);
    if (malloc(SIZE_MAX) || calloc(SIZE_MAX, 2) ||
        malloc((size_t)AETHER_MEMORY_MAX_PAGES * AETHER_PAGE_SIZE)) return fail();
    uint8_t *a = malloc(128), *b = malloc(128), *c = malloc(128);
    if (!a || !b || !c) return fail();
    free(b);
    free(a);
    uint8_t *joined = malloc(240);
    if (joined != a) return fail();
    free(joined);
    free(c);
    int64_t threads[4];
    for (unsigned i = 0; i < 4; ++i) {
        threads[i] = aether_thread_create(stress, (void *)(uintptr_t)i, 2);
        if (threads[i] <= 0) return fail();
    }
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 4u)
        (void)aether_call0(AETHER_SYS_YIELD);
    __atomic_store_n(&go, 1u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 4; ++i)
        if (aether_thread_join((uint64_t)threads[i]) != 0) return fail();
    /* Every empty allocator arena should have been returned to the kernel. */
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS; ++i) {
        maps[i] = aether_call1(AETHER_SYS_MEMORY_MAP, 1);
        if (maps[i] <= 0) return fail();
    }
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS; ++i)
        if (aether_call1(AETHER_SYS_MEMORY_UNMAP, (uint64_t)maps[i]) != 0) return fail();
    /* Leave one mapping owned by the address space for exit cleanup. */
    if (aether_call1(AETHER_SYS_MEMORY_MAP, 1) <= 0) return fail();
    aether_write("AETHER USER MEMORY OK\n", sizeof("AETHER USER MEMORY OK\n") - 1);
    return ROOT_EXIT;
}
