#ifndef AETHER_MUTEX_H
#define AETHER_MUTEX_H

#include "aether.h"

/* Non-recursive, process-private mutex. The object must remain mapped while
   any thread can use or wait on it. */
struct aether_mutex { uint32_t state; };
#define AETHER_MUTEX_INIT {0u}

static inline bool aether_mutex_try_lock(struct aether_mutex *mutex) {
    uint32_t expected = 0;
    return __atomic_compare_exchange_n(&mutex->state, &expected, 1u, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static inline void aether_mutex_lock(struct aether_mutex *mutex) {
    if (aether_mutex_try_lock(mutex)) return;
    while (__atomic_exchange_n(&mutex->state, 2u, __ATOMIC_ACQUIRE) != 0)
        (void)aether_futex_wait(&mutex->state, 2u);
}

static inline void aether_mutex_unlock(struct aether_mutex *mutex) {
    if (__atomic_exchange_n(&mutex->state, 0u, __ATOMIC_RELEASE) == 2u)
        (void)aether_futex_wake(&mutex->state, 1);
}

#endif
