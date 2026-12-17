# Dynamic user memory

AEX programs can request anonymous memory with `MEMORY_MAP` (syscall 38)
and release it with `MEMORY_UNMAP` (syscall 39). The C helpers
`aether_memory_map(pages)` and `aether_memory_unmap(base)` are in
`userspace/include/aether.h`.

The map call accepts 1–256 pages of 4096 bytes. It returns a page-aligned
virtual address or a negative error in RAX. The C helper returns null on
failure. Pages are committed and zero-filled immediately. They are writable,
user-accessible and non-executable. Each mapping has one unmapped guard page
on either side. The kernel chooses the address from the user heap window.

The unmap call accepts only the exact base of a mapping in the caller's
address space. It releases the whole mapping and returns zero on success.
Invalid sizes or bases return `-EINVAL`. The address space supports up to
sixteen anonymous mappings, and a full mapping table returns `-EAGAIN`.
Allocation failure returns `-ENOMEM`. Threads share mappings and can release
them, so programs must synchronize access before unmapping. TLB invalidation
completes before physical pages are returned to the allocator.
Thread-local mappings owned by the kernel cannot be unmapped directly.
An attempt returns `-EBUSY`. They are released when their owning task is
reaped or its address space is destroyed.

## C allocator

Link `userspace/stdlib.c` into an AEX program to use the declarations in
`userspace/include/stdlib.h`. The allocator provides `malloc`, `free`,
`calloc` and `realloc`, with 16-byte alignment, block splitting, adjacent
block coalescing and release of empty arenas. A failed `realloc` leaves the
original allocation intact. The allocator is shared across threads and uses
a process-private mutex that blocks with futexes during contention. Terminating a
thread while it holds that lock can leave the allocator locked.

For example, build a program with

```sh
./scripts/build-aex-c.sh path/to/program.c build/program.aex program userspace/stdlib.c
```

The current implementation maps arenas of at least 16 pages. A single
allocation must fit in one 256-page mapping, including allocator metadata.
Other mappings and thread stacks consume address-space region slots too.
The allocator has no `errno` or aligned-allocation API. Invalid frees are
ignored. Demand paging, partial unmapping and protection changes are not
implemented.

## Verification

`make user-memory-test` exercises mapping limits, address reuse and rollback
after injected frame-allocation and page-mapping failures using host-side
stubs. `make memory-qemu-test` boots BIOS and UEFI with 1, 2, 4 and 8
virtual CPUs. The AEX fixture checks zeroed pages, guard faults, shared
mappings, faults after unmapping, allocation alignment, coalescing, overflow,
reallocation and concurrent allocator use. It also leaves a mapping for
address-space teardown. These tests cover emulated CPUs. Physical AMD
hardware remains unverified.
