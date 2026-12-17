#include "include/aether.h"

#define ROOT_EXIT UINT64_C(0x4145582d52554e31)
static unsigned ready, release_workers;
static uintptr_t stack_addresses[2];
static unsigned values[2];
static unsigned spinning;

static uint64_t guard_fault(void *argument) {
    (void)argument;
    uintptr_t rsp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(rsp));
    volatile uint8_t *guard = (volatile uint8_t *)((rsp & ~(uintptr_t)4095) - 4096u);
    *guard = 1;
    return 1;
}

static uint64_t spin(void *argument) {
    (void)argument;
    __atomic_store_n(&spinning, 1u, __ATOMIC_RELEASE);
    for (;;) __asm__ volatile("pause" ::: "memory");
    __builtin_unreachable();
}

static uint64_t gated(void *argument) {
    while (!__atomic_load_n(&release_workers, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    return (uintptr_t)argument;
}

static uint64_t worker(void *argument) {
    unsigned id = (unsigned)(uintptr_t)argument;
    volatile unsigned local = id;
    if (id >= 2) return 1;
    stack_addresses[id] = (uintptr_t)&local;
    values[id] = 100u + id;
    __atomic_add_fetch(&ready, 1u, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&release_workers, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
    return local + 100u;
}

static uint64_t survivor(void *argument) {
    if (argument != &ready) return 1;
    uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 10u;
    while ((int64_t)((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - deadline) < 0)
        (void)aether_call0(AETHER_SYS_YIELD);
    aether_write("AETHER THREAD SURVIVED ROOT\n", sizeof("AETHER THREAD SURVIVED ROOT\n") - 1);
    return 0;
}

static uint64_t fail(void) {
    aether_write("AETHER THREAD TEST FAILED\n", sizeof("AETHER THREAD TEST FAILED\n") - 1);
    return 1;
}

uint64_t aether_main(void) {
    if (aether_call4(AETHER_SYS_THREAD_CREATE, 0, 0, 1, 0) != -AETHER_EFAULT ||
        aether_call4(AETHER_SYS_THREAD_CREATE, (uintptr_t)&ready, 0, 1, 0) != -AETHER_EFAULT ||
        aether_call4(AETHER_SYS_THREAD_CREATE, (uintptr_t)aether_thread_start, 0, 0, 0) != -AETHER_EINVAL ||
        aether_call4(AETHER_SYS_THREAD_CREATE, (uintptr_t)aether_thread_start, 0, 9, 0) != -AETHER_EINVAL)
        return fail();
    for (unsigned round = 0; round < 8; ++round) {
        __atomic_store_n(&ready, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&release_workers, 0u, __ATOMIC_RELAXED);
        int64_t first = aether_thread_create(worker, (void *)(uintptr_t)0, 1);
        int64_t second = aether_thread_create(worker, (void *)(uintptr_t)1, 3);
        if (first <= 0 || second <= 0 || first == second) return fail();
        while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 2u)
            (void)aether_call0(AETHER_SYS_YIELD);
        if (!stack_addresses[0] || !stack_addresses[1] ||
            stack_addresses[0] == stack_addresses[1] || values[0] != 100 || values[1] != 101)
            return fail();
        /* Keep work runnable across timer ticks on emulated secondary CPUs. */
        uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 3u;
        while ((int64_t)((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - deadline) < 0)
            (void)aether_call0(AETHER_SYS_YIELD);
        __atomic_store_n(&release_workers, 1u, __ATOMIC_RELEASE);
        if (aether_thread_join((uint64_t)first) != 100 ||
            aether_thread_join((uint64_t)second) != 101 ||
            aether_thread_join((uint64_t)first) >= 0) return fail();
    }
    int64_t fault = aether_thread_create(guard_fault, 0, 1);
    if (fault <= 0 || (uint64_t)aether_thread_join((uint64_t)fault) !=
                       UINT64_C(0xffff00000000000e)) return fail();
    int64_t busy = aether_thread_create(spin, 0, 1);
    if (busy <= 0) return fail();
    while (!__atomic_load_n(&spinning, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    if (aether_call1(AETHER_SYS_TASK_TERMINATE, (uint64_t)busy) != 0 ||
        aether_thread_join((uint64_t)busy) != -125) return fail();
    __atomic_store_n(&release_workers, 0u, __ATOMIC_RELAXED);
    int64_t handles[4];
    for (unsigned i = 0; i < 4; ++i) {
        handles[i] = aether_thread_create(gated, (void *)(uintptr_t)i, 1);
        if (handles[i] <= 0) return fail();
    }
    if (aether_thread_create(gated, 0, 1) != -11) return fail();
    __atomic_store_n(&release_workers, 1u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 4; ++i)
        if (aether_thread_join((uint64_t)handles[i]) != (int64_t)i) return fail();
    aether_write("AETHER THREAD JOIN OK\n", sizeof("AETHER THREAD JOIN OK\n") - 1);
    if (aether_thread_create(survivor, &ready, 2) <= 0) return fail();
    return ROOT_EXIT;
}
