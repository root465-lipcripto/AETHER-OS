# AETHER syscall ABI v1

The x86-64 DPL-3 `int 0x80` gate takes the syscall number in `RAX`; arguments use `RDI`, `RSI`, `RDX`, `R10`, `R8`, and `R9`. A normal result replaces `RAX`. Errors are negative AETHER error numbers. Other general registers are restored from the saved task frame.

| Number | Operation | Arguments | Result |
| --- | --- | --- | --- |
| 0 | `ABI_VERSION_GET` | none | ABI version (`1`) |
| 1 | `CONSOLE_WRITE` | `RDI`: user buffer, `RSI`: byte length | bytes written, or a negative error |
| 2 | `YIELD` | none | `0`; another runnable task may run first |
| 3 | `IPC_SEND` | `RDI`: receiver handle, `RSI`: source buffer, `RDX`: byte length | bytes copied, or a negative error |
| 4 | `IPC_RECEIVE` | `RDI`: writable destination, `RSI`: capacity | bytes copied, or a negative error |
| 5 | `TASK_EXIT` | none | does not return |
| 6 | `TASK_CREATE` | `RDI`: user filename bytes, `RSI`: filename length | opaque child handle, or a negative error |

`CONSOLE_WRITE` accepts at most 256 bytes. For non-empty writes, the kernel checks user-window bounds and every mapped page before reading any byte. `IPC_SEND` and `IPC_RECEIVE` accept at most 64 bytes and copy through a one-message mailbox. They validate the complete user range and require writable mappings for receive destinations. Receive is nonblocking: an empty mailbox returns `-EAGAIN`; a send to a full mailbox also returns `-EAGAIN`. An unknown or unauthorized receiver handle returns `-EBADF`, an invalid user range returns `-EFAULT`, an oversized request returns `-E2BIG`, and an unknown syscall returns `-ENOSYS`.

`TASK_CREATE` accepts a 1–56 byte root-level AFS filename without a NUL or slash. The kernel copies the complete name from mapped user memory before lookup, validates the AEX image, then builds a READY task in a separate address space. The returned 64-bit handle is opaque and monotonically allocated during this boot. Each task may have at most one live child; six AEX slots are available in the fixed eight-slot pool. Each AEX still obeys the image limits: 256 KiB code, 64 KiB data+BSS, and 1–8 stack pages. Invalid user memory returns `-EFAULT`, a long name returns `-E2BIG`, malformed names return `-EINVAL`, a missing file returns `-ENOENT`, an invalid AEX returns `-ENOEXEC`, allocation failure returns `-ENOMEM`, and a full pool or child quota returns `-EAGAIN`. There is no wait syscall. If a parent exits first, its child continues and loses its parent IPC capability.

The current task service starts two built-in ring-3 test tasks with separate address-space roots. The kernel gives each task its peer handle in `R12`; send checks that handle against the sender's configured peer. The test verifies a bad handle, an unmapped send range, an oversized send, a two-way message exchange, cooperative yield, task exit, and successful release of task page tables and user code/stack frames. A bounded kernel task API can also load AEX v1 programs from a mounted AFS volume into independent address spaces. The BIOS QEMU AFS test loads two copies, checks initialized data and zeroed BSS from ring 3, runs both through `TASK_EXIT`, and rejects a checksum-damaged image.

The scheduler is single-CPU and cooperative: it switches only on yield and exit. If a task yields while it is the only runnable task, it resumes itself. The fixed task pool reuses dead slots after cleanup; live handles are not reused during a boot. Parent and child can send one bounded message to each other through their handles. IPC does not block, queue multiple messages, or include sender metadata. Timer preemption, synchronization, network, and device services are not implemented. The normal boot does not yet start an AFS-backed user session; the tested launch path runs through the BIOS AFS integration configuration. See [AEX v1](AEX_V1.md) for executable format limits.
