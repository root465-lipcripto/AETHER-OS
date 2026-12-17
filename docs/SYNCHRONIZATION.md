# User thread synchronization

AETHER provides process-private futexes and a non-recursive mutex in
`userspace/include/aether_mutex.h`.

```c
#include "include/aether_mutex.h"

static struct aether_mutex lock = AETHER_MUTEX_INIT;

void update_shared_state(void) {
    aether_mutex_lock(&lock);
    /* Access shared data. */
    aether_mutex_unlock(&lock);
}
```

`aether_mutex_try_lock` returns immediately with a boolean result.
The lock uses atomic acquire and release operations for the uncontended
path. Contending threads sleep in the kernel and an unlock wakes one waiter.
The mutex is non-recursive, has no ownership checks and is not robust against
termination of a thread holding it. Keep the mutex mapped until all users
have stopped accessing it.

## Futex operations

`aether_futex_wait(word, expected)` checks an aligned, writable 32-bit word
and blocks only if it equals `expected`. A mismatch returns `-EAGAIN`.
`aether_futex_wake(word, count)` makes up to `count` waiters runnable and
returns the number woken. A wake does not change the word. Waiters should
recheck their condition in a loop after waking.

The key consists of the address space and virtual address. Identical virtual
addresses in separate AEX programs do not share waiters. The kernel
serializes the value check and queue insertion with wake and unmap operations.
Programs must use atomic operations to publish changes before waking.

An unaligned word returns `-EINVAL`. An invalid or non-writable address
returns `-EFAULT`. Removing a mapping or a thread stack wakes waiters on
that range with `-EFAULT`. There is no timeout, priority ordering, shared
file-backed futex or owner-death recovery in this version.

The C allocator uses this mutex to protect its arena lists. A thread
terminated while holding the allocator lock can prevent further allocations
in that address space.

## Verification

`make futex-qemu-test` boots BIOS and UEFI with 1, 2, 4 and 8 virtual CPUs.
The fixture checks mismatched values, invalid addresses, wake counts,
mutual exclusion under contention, wake on mapping or stack removal and isolation between
address spaces. Multiprocessor runs also require evidence of user execution
on at least two CPUs. Physical hardware remains unverified.
