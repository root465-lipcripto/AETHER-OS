#include "include/aether.h"

#define ROOT_EXIT UINT64_C(0x4145582d52554e31)
struct probe_args { uint64_t seed; uint32_t *ready, *gate; };
extern uint64_t aether_fpu_probe(void *argument);
static struct probe_args args[4];
static uint32_t ready, gate;

static uint64_t fail(void) {
    aether_write("AETHER USER TEST FAILED\n", sizeof("AETHER USER TEST FAILED\n") - 1);
    return 1;
}

uint64_t aether_main(void) {
    volatile double left = 1.5, right = 2.25;
    if (left + right != 3.75) return fail();
    int64_t handles[4];
    for (unsigned i = 0; i < 4; ++i) {
        args[i] = (struct probe_args){i + 1u, &ready, &gate};
        handles[i] = aether_thread_create(aether_fpu_probe, &args[i], 1);
        if (handles[i] <= 0) return fail();
    }
    /* No syscalls here. On one CPU the timer must preempt the probes. */
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 4u)
        __asm__ volatile("pause" ::: "memory");
    __atomic_store_n(&gate, 1u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 4; ++i)
        if (aether_thread_join(handles[i]) != 0) return fail();
    aether_write("AETHER FPU CONTEXT OK\n", sizeof("AETHER FPU CONTEXT OK\n") - 1);
    return ROOT_EXIT;
}
