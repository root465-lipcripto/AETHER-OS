#include "include/aether.h"

#define ROOT_EXIT UINT64_C(0x4145582d52554e31)
static __thread uint64_t initialized = UINT64_C(0x123456789abcdef0);
static __thread uint32_t zero;
static __thread uint8_t aligned_data[64] __attribute__((aligned(64)));
static uint32_t ready, gate;

static uint64_t hold(void *argument) {
    (void)argument;
    if (initialized != UINT64_C(0x123456789abcdef0) || zero) return 1;
    __atomic_store_n(&ready, 1u, __ATOMIC_RELEASE);
    for (;;) __asm__ volatile("pause" ::: "memory");
    __builtin_unreachable();
}

static uintptr_t tls_base(void) {
    uintptr_t self;
    __asm__ volatile("movq %%fs:0, %0" : "=r"(self));
    return self;
}

static uint64_t worker(void *argument) {
    uint32_t id = (uint32_t)(uintptr_t)argument;
    if (initialized != UINT64_C(0x123456789abcdef0) || zero || aligned_data[0] ||
        ((uintptr_t)aligned_data & 63u) || tls_base() != (uintptr_t)aether_call0(AETHER_SYS_TLS_GET))
        return 1;
    initialized = id;
    zero = id + 10u;
    aligned_data[0] = (uint8_t)id;
    __atomic_add_fetch(&ready, 1u, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&gate, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
    for (unsigned i = 0; i < 100; ++i) {
        if (initialized != id || zero != id + 10u || aligned_data[0] != id) return 2;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return 0;
}

static uint64_t fail(void) {
    aether_write("AETHER USER TEST FAILED\n", sizeof("AETHER USER TEST FAILED\n") - 1);
    return 1;
}

uint64_t aether_main(void) {
    uintptr_t base = tls_base();
    if (!base || base != (uintptr_t)aether_call0(AETHER_SYS_TLS_GET) ||
        initialized != UINT64_C(0x123456789abcdef0) || zero || aligned_data[0] ||
        ((uintptr_t)aligned_data & 63u)) return fail();
    if (aether_memory_unmap((void *)(base & ~(uintptr_t)4095)) != -AETHER_EBUSY ||
        aether_call2(AETHER_SYS_TLS_SET, 0, 0) != -AETHER_EBUSY) return fail();
    initialized = 77;
    zero = 88;
    aligned_data[0] = 99;
    int64_t workers[4];
    for (unsigned i = 0; i < 4; ++i) {
        workers[i] = aether_thread_create(worker, (void *)(uintptr_t)(i + 1u), 1);
        if (workers[i] <= 0) return fail();
    }
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 4u)
        (void)aether_call0(AETHER_SYS_YIELD);
    __atomic_store_n(&gate, 1u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 4; ++i)
        if (aether_thread_join(workers[i]) != 0) return fail();
    __atomic_store_n(&ready, 0u, __ATOMIC_RELAXED);
    int64_t stopped = aether_thread_create(hold, 0, 1);
    if (stopped <= 0) return fail();
    while (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    if (aether_call1(AETHER_SYS_TASK_TERMINATE, stopped) != 0 ||
        aether_thread_join(stopped) != -125) return fail();
    if (initialized != 77 || zero != 88 || aligned_data[0] != 99 || tls_base() != base)
        return fail();
    /* Reaping all workers must release their owned TLS mappings. */
    void *maps[AETHER_MEMORY_MAX_MAPPINGS - 1u];
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS - 1u; ++i)
        if (!(maps[i] = aether_memory_map(1))) return fail();
    for (unsigned i = 0; i < AETHER_MEMORY_MAX_MAPPINGS - 1u; ++i)
        if (aether_memory_unmap(maps[i]) != 0) return fail();
    aether_write("AETHER TLS OK\n", sizeof("AETHER TLS OK\n") - 1);
    return ROOT_EXIT;
}
