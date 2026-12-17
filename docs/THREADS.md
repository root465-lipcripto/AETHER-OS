# User threads

AEX programs can create a thread in their existing address space with
`THREAD_CREATE` (syscall 37). The C helper in `userspace/include/aether.h`
starts a function and turns its return value into a task exit value.

```c
static uint64_t work(void *argument) {
    return *(const unsigned *)argument;
}

unsigned value = 42;
int64_t thread = aether_thread_create(work, &value, 2);
if (thread > 0) {
    int64_t result = aether_thread_join((uint64_t)thread);
    /* result is 42 */
}
```

The raw syscall takes an executable user entry address in RDI, two initial
integer arguments in RSI and R10, and a stack size in pages in RDX. At entry,
the arguments are in RDI and RSI. The stack follows the x86-64 System V
function-entry alignment and has unmapped guard pages on both sides. The
entry must terminate explicitly or use the C helper. Stack sizes range from
one to eight 4 KiB pages. An invalid entry returns `-EFAULT`, an invalid
size returns `-EINVAL`, a full task pool or child quota returns `-EAGAIN`,
and allocation failure returns `-ENOMEM`.

Threads share code, data, BSS and the address-space mappings. Each has its own
stack, saved integer registers, kernel stack, mailbox, task handle and child
list. Stacks are writable by other threads in the same address space. Use
atomic operations or other synchronization for shared data. C thread-local
storage is initialized separately for each thread as described in
[Thread-local storage](TLS.md). The process-private mutex API is described in
[Synchronization](SYNCHRONIZATION.md). x87 and SSE2 state is preserved as
described in [Floating-point state](FLOATING_POINT.md).

The creating task owns the thread handle and can use the existing
`TASK_WAIT`, `TASK_STATUS` and `TASK_TERMINATE` operations. The wait
returns the thread's 64-bit exit value and releases its resources. A thread
inherits the creator's filesystem and network rights. IPC grants and graphical
surfaces remain per task. Each task can own four unreaped children, and the
system has six AEX task slots shared by programs and threads.

The address space remains alive while any task references it. If a creator
exits, its live children continue with their parent relationship detached.
When a thread is reaped, its stack mapping is removed and TLB invalidation
finishes before its physical pages are freed. The last reference releases the
whole address space. An exited child that still has a parent retains its
resources until it is reaped.

## Verification

`make threads-qemu-test` builds BIOS and UEFI images and boots each with
1, 2, 4 and 8 virtual CPUs. The AEX fixture checks invalid entry addresses
and stack sizes, repeated creation and joining, distinct stacks, shared
values, guard-page fault isolation, termination and the child quota. It also
checks that a thread continues after its creator exits. Multiprocessor runs
require evidence of user execution on at least two CPUs. These are QEMU
results. Physical AMD hardware has not been validated.
