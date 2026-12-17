#include "include/aether.h"
#include "include/aether_mutex.h"

#define ROOT_EXIT UINT64_C(0x4145582d52554e31)
static uint32_t word = 7;
static uint32_t started, gate;
static uintptr_t stack_address;
static struct aether_mutex mutex = AETHER_MUTEX_INIT;
static unsigned counter;

static uint64_t increment(void *argument) {
    (void)argument;
    for (unsigned i = 0; i < 100; ++i) {
        aether_mutex_lock(&mutex);
        unsigned value = counter;
        if ((i & 15u) == 0) (void)aether_call0(AETHER_SYS_YIELD);
        counter = value + 1u;
        aether_mutex_unlock(&mutex);
    }
    return 0;
}

static uint64_t overlap(void *argument) {
    (void)argument;
    __atomic_store_n(&started, 1u, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&gate, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
    return 0;
}

static uint64_t waiter(void *argument) {
    uint32_t *address = (uint32_t *)argument;
    return (uint64_t)aether_futex_wait(address, __atomic_load_n(address, __ATOMIC_ACQUIRE));
}

static uint64_t stack_owner(void *argument) {
    (void)argument;
    uint32_t local = 7;
    __atomic_store_n(&stack_address, (uintptr_t)&local, __ATOMIC_RELEASE);
    for (;;) __asm__ volatile("pause" ::: "memory");
    __builtin_unreachable();
}

static bool blocked(uint64_t handle) {
    for (;;) {
        int64_t state = aether_call1(AETHER_SYS_TASK_STATUS, handle);
        if (state == 3) return true;
        if (state < 0 || state == AETHER_TASK_STATUS_EXITED) return false;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
}

static uint64_t fail(void) {
    aether_write("AETHER USER TEST FAILED\n", sizeof("AETHER USER TEST FAILED\n") - 1);
    return 1;
}

uint64_t aether_main(void) {
    int64_t concurrent = aether_thread_create(overlap, 0, 1);
    if (concurrent <= 0) return fail();
    while (!__atomic_load_n(&started, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    uint64_t deadline = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 5u;
    while ((int64_t)((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - deadline) < 0)
        __asm__ volatile("pause" ::: "memory");
    __atomic_store_n(&gate, 1u, __ATOMIC_RELEASE);
    if (aether_thread_join(concurrent) != 0) return fail();
    int64_t workers[4];
    for (unsigned i = 0; i < 4; ++i) {
        workers[i] = aether_thread_create(increment, 0, 1);
        if (workers[i] <= 0) return fail();
    }
    for (unsigned i = 0; i < 4; ++i)
        if (aether_thread_join(workers[i]) != 0) return fail();
    if (counter != 400 || !aether_mutex_try_lock(&mutex)) return fail();
    aether_mutex_unlock(&mutex);
    if (aether_futex_wait(&word, 8) != -AETHER_EAGAIN ||
        aether_futex_wait((uint32_t *)((uintptr_t)&word + 1u), 7) != -AETHER_EINVAL ||
        aether_futex_wake((uint32_t *)0, 1) != -AETHER_EFAULT ||
        aether_futex_wake(&word, 1) != 0) return fail();
    int64_t first = aether_thread_create(waiter, &word, 1);
    int64_t second = aether_thread_create(waiter, &word, 1);
    if (first <= 0 || second <= 0 || !blocked(first) || !blocked(second)) return fail();
    if (aether_futex_wake(&word, 0) != 0 || aether_futex_wake(&word, 1) != 1 ||
        aether_futex_wake(&word, 8) != 1 ||
        aether_thread_join(first) != 0 || aether_thread_join(second) != 0 ||
        aether_futex_wake(&word, 1) != 0) return fail();

    uint32_t *page = aether_memory_map(1);
    if (!page) return fail();
    __atomic_store_n(page, 3u, __ATOMIC_RELEASE);
    int64_t waiting = aether_thread_create(waiter, page, 1);
    if (waiting <= 0 || !blocked(waiting) || aether_memory_unmap(page) != 0 ||
        aether_thread_join(waiting) != -AETHER_EFAULT) return fail();

    int64_t owner = aether_thread_create(stack_owner, 0, 1);
    if (owner <= 0) return fail();
    uintptr_t address;
    while (!(address = __atomic_load_n(&stack_address, __ATOMIC_ACQUIRE)))
        (void)aether_call0(AETHER_SYS_YIELD);
    waiting = aether_thread_create(waiter, (void *)address, 1);
    if (waiting <= 0 || !blocked(waiting) ||
        aether_call1(AETHER_SYS_TASK_TERMINATE, owner) != 0 ||
        aether_thread_join(owner) != -125 ||
        aether_thread_join(waiting) != -AETHER_EFAULT) return fail();

    static const char child_name[] = "futex-child";
    int64_t child = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
                                 (uintptr_t)child_name, sizeof(child_name) - 1, 0);
    if (child <= 0) return fail();
    page = aether_memory_map(1);
    if (!page) return fail();
    uint64_t remote_address = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&remote_address,
                     sizeof(remote_address), (uintptr_t)&sender) != sizeof(remote_address) ||
        sender != (uint64_t)child || remote_address != (uintptr_t)page || !blocked(child) ||
        aether_futex_wake(page, 1) != 0 ||
        aether_call1(AETHER_SYS_TASK_TERMINATE, child) != 0 ||
        aether_thread_join(child) != -125 || aether_memory_unmap(page) != 0) return fail();

    aether_write("AETHER FUTEX OK\n", sizeof("AETHER FUTEX OK\n") - 1);
    return ROOT_EXIT;
}
