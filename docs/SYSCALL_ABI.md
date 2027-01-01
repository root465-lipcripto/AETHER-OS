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
| 7 | `AFS_READ` | `RDI`: filename, `RSI`: filename length, `RDX`: file offset, `R10`: writable destination, `R8`: capacity | bytes read (zero at EOF or zero capacity), or a negative error |
| 8 | `AFS_WRITE` | `RDI`: filename, `RSI`: filename length, `RDX`: source buffer, `R10`: byte length | bytes stored, or a negative error |
| 9 | `CONSOLE_READ` | `RDI`: writable destination, `RSI`: capacity (max 128) | line length without newline, or a negative error |
| 10 | `AFS_LIST` | `RDI`: writable destination, `RSI`: capacity (max 4096) | newline-delimited root filenames, or a negative error |
| 11 | `TASK_WAIT` | `RDI`: caller-owned immediate child task handle | child exit value, or a negative error |
| 12 | `TASK_STATUS` | `RDI`: caller-owned immediate child task handle | `1` READY, `2` RUNNING, `3` BLOCKED, `4` EXITED; negative error otherwise. If EXITED, `RDX` contains the child's exit value. |
| 13 | `TASK_CREATE_WITH_RIGHTS` | `RDI`: user filename bytes, `RSI`: filename length, `RDX`: requested child rights mask | opaque child handle, or a negative error |
| 14 | `TASK_CREATE_WITH_CAPS` | `RDI`: AEX filename, `RSI`: length, `RDX`: child root-wide rights mask, `R10`: capability table, `R8`: descriptor count (max 8) | opaque child handle, or a negative error |
| 15 | `TASK_TERMINATE` | `RDI`: caller-owned immediate child task handle | `0` if termination was requested, `1` if the child had already exited, or a negative error |
| 16 | `SURFACE_CREATE` | `RDI`: width, `RSI`: height | caller-owned opaque surface handle, or a negative error |
| 17 | `SURFACE_UPDATE` | `RDI`: surface handle, `RSI`: byte offset, `RDX`: user source, `R10`: byte length | bytes copied, or a negative error |
| 18 | `SURFACE_PRESENT` | `RDI`: surface handle, `RSI`: signed 32-bit screen x, `RDX`: signed 32-bit screen y | `0` when composed, or a negative error |
| 19 | `SURFACE_DESTROY` | `RDI`: surface handle | `0`, or a negative error |
| 20 | `INPUT_KEY_READ` | none | translated key byte, or a negative error |
| 21 | `INPUT_MOUSE_READ` | `RDI`: writable 8-byte event destination | `1` when an event is copied, or a negative error |
| 22 | `IPC_RECEIVE_BLOCKING` | `RDI`: writable destination, `RSI`: capacity | bytes copied after a message arrives, or a negative error |
| 23 | `IPC_RECEIVE_FROM` | `RDI`: writable destination, `RSI`: capacity, `RDX`: writable sender-handle output | bytes copied and sender handle returned in memory, or a negative error |
| 24 | `IPC_RECEIVE_BLOCKING_FROM` | same as 23 | blocks for a message, then copies bytes and sender handle |
| 25 | `IPC_GRANT` | `RDI`: sender child handle, `RSI`: receiver sibling handle | `0` when send authority is granted, or a negative error |
| 26 | `IPC_PEER_ALIVE` | `RDI`: explicitly granted peer handle | `1` while the granted peer is live, or `-EBADF` when the grant/peer is no longer live |
| 27 | `NET_FRAME_SEND` | `RDI`: readable Ethernet frame, `RSI`: byte length | bytes sent, or a negative error |
| 28 | `NET_FRAME_RECEIVE` | `RDI`: writable frame buffer, `RSI`: capacity, `RDX`: writable 8-byte length output | bytes received, or a negative error |
| 29 | `NET_GET_MAC` | `RDI`: writable 6-byte MAC address output | `0`, or a negative error |
| 30 | `CLOCK_TICKS` | none | unsigned 64-bit count of delivered timer interrupts, nominally 100 per second |
| 31 | `RANDOM` | writable destination and length | bytes written, or a negative error |
| 32 | `CONSOLE_READ_INTERRUPTIBLE` | same as 9 | line length, or `-EAGAIN` when IPC is pending before a line begins |
| 33 | `TASK_CREATE_WITH_ARGS` | same as 14, plus `R9`: readable argument descriptor | child handle, or a negative error |
| 34 | `WAIT_EVENT` | `RDI`: maximum wait in timer ticks, 0–1000 | `0` timeout, `1` pending IPC, `2` exited child, or a negative error |
| 35 | `IPC_REVOKE` | `RDI`: sender child, `RSI`: receiver child | `0` after removing the explicit grant, or a negative error |
| 36 | `IPC_SEND_BLOCKING` | same as 3 | bytes copied after space becomes available, or a negative error |
| 37 | `THREAD_CREATE` | RDI: executable user entry, RSI: first argument, RDX: stack pages, R10: second argument | child thread handle, or a negative error |
| 38 | `MEMORY_MAP` | RDI: page count, 1–256 | zero-filled writable NX mapping base, or a negative error |
| 39 | `MEMORY_UNMAP` | RDI: exact mapping base | 0, or a negative error |
| 40 | `FUTEX_WAIT` | RDI: aligned writable 32-bit word, RSI: expected value | blocks while equal, then returns 0 or a negative error |
| 41 | `FUTEX_WAKE` | RDI: aligned writable 32-bit word, RSI: maximum waiters | number woken, or a negative error |
| 42 | `TLS_SET` | RDI: FS base, RSI: owned anonymous mapping base or zero | 0, or a negative error |
| 43 | `TLS_GET` | none | current task's FS base |
| 44 | `CLOCK_UTC` | none | UTC as `YYYYMMDDHHMMSS`, or zero when the boot RTC was unavailable |
| 45 | `NET_WAIT` | RDI: maximum wait in timer ticks, 0–1000 | 1 when RX is already pending, 2 when woken by RX, 0 on timeout or pending IPC, or a negative error |
| 46 | `AFS_RENAME` | RDI: source name, RSI: source length, RDX: destination name, R10: destination length | 0 on success, or a negative error |
| 47 | `AFS_DELETE` | RDI: filename, RSI: filename length | 0 on success, or a negative error |
| 48 | `AFS_PATH_READ` | same as 7, with a path | bytes read, or a negative error |
| 49 | `AFS_PATH_LIST` | RDI: path, RSI: length, RDX: writable destination, R10: capacity | newline-delimited entries, or a negative error |
| 50 | `AFS_MKDIR` | RDI: path, RSI: length | 0 on success, or a negative error |
| 51 | `AFS_PATH_WRITE` | same as 8, with a path | bytes stored, or a negative error |
| 52 | `AFS_PATH_RENAME` | same as 46, with paths | 0 on success, or a negative error |
| 53 | `AFS_PATH_DELETE` | RDI: path, RSI: length | 0 on success, or a negative error |
| 54 | `TASK_CREATE_WITH_PATH_CAP` | RDI: root AEX name, RSI: name length, RDX: path, R10: path length, R8: rights | child handle, or a negative error |
| 55 | `SURFACE_FULLSCREEN` | RDI: owned surface handle, RSI: 0 or 1 | 0, or a negative error |
| 56 | `TASK_CREATE_CAPTURE` | RDI: root AEX name, RSI: length, RDX: child rights, R10: optional argument descriptor | child handle, or a negative error |
| 57 | `TASK_CAPTURE_READ` | RDI: immediate child handle, RSI: writable buffer, RDX: capacity (1–256) | bytes copied, zero if empty, or a negative error |
| 58 | `TASK_INPUT_WRITE` | RDI: immediate captured child, RSI: readable buffer, RDX: length (0–256) | bytes queued, or a negative error |
| 59 | `TASK_CREATE_STREAM` | RDI: root AEX name, RSI: length, RDX: child rights, R10: optional argument descriptor | child handle, or a negative error |
| 60 | `TASK_STREAM_READ` | RDI: writable buffer, RSI: capacity (1–256) | bytes read, zero at EOF, or a negative error |
| 61 | `TASK_REVOKE_RIGHTS` | RDI: direct child handle, RSI: nonzero AFS and/or NET rights mask | 0, or a negative error |
| 62 | `TASK_CREATE_WITH_CAPS_AND_ARGS` | same authority checks as 14, with `R10`: capability table, `R8`: count (max 8), and `R9`: argument descriptor as in 33 | opaque child handle, or a negative error |
| 63 | `TASK_CHILDREN` | `RDI`: writable array of up to four `aether_task_child_info` entries, `RSI`: array capacity (0–4) | number of caller-owned direct children copied; `-E2BIG` if capacity is too small (`RDX` has the required count), or a negative error |
| 64 | `AFS_SPACE` | `RDI`: writable pointer to a 24-byte `aether_afs_space_info` | `0`, or a negative error |
| 65 | `REBOOT` | none | does not return; requires `SYSTEM_CONTROL`, otherwise `-EACCES` |
| 66 | `POWEROFF` | none | does not return; requires `SYSTEM_CONTROL`, or `-ENODEV` if ACPI shutdown is unavailable |
| 67 | `TASK_SYSTEM_LIST` | `RDI`: writable array of up to 10 88-byte `aether_task_system_info` entries, `RSI`: array capacity | number of live or exited AEX processes copied; `-E2BIG` with required count in `RDX`, or a negative error |
| 68 | `MEMORY_INFO` | `RDI`: writable 16-byte `aether_memory_info` result | `0`, or `-EACCES`, `-EFAULT`, or `-EIO` |

`AFS_DELETE` removes a root file and releases its inode and allocated blocks.
It requires the AFS delete right for that name. Write and rename rights alone
do not authorize deletion. A missing file returns `-ENOENT`, an invalid name
returns `-EINVAL`, and a bad user range returns `-EFAULT`. The journal covers
the directory, inode and allocation bitmap together. An I/O error can leave
the outcome uncertain until recovery completes. Deletion does not securely
erase the file's former data blocks.

`SYSTEM_CONTROL` is a delegable task right (`0x80`) for the reboot and poweroff
syscalls. Only boot `init.aex` receives it automatically. Children receive no
system-control authority unless their parent explicitly delegates the right;
the parent cannot grant it unless it already holds it. A task without this
right receives `-EACCES` from both calls before any platform operation occurs.

`AFS_RENAME` moves a root directory entry without changing its file data.
Each name requires AFS write or AFS rename authority, including when the task
has filename-scoped capabilities. The rename right alone does not permit
creating or writing file contents. Names must be 1–56 bytes and cannot contain
slashes or NUL bytes or equal `.` or `..`. An existing destination, including
the source name itself, returns `-EEXIST`. A missing source returns `-ENOENT`.
Invalid names return `-EINVAL`, invalid user ranges return `-EFAULT`, and
missing authority returns `-EACCES`. The operation uses the same ordered
journal and recovery path as writes. An I/O error can leave the outcome
uncertain until recovery completes.

`NET_WAIT` requires the network right. With MSI-X unavailable, the wait is
limited to one tick so the caller can check the receive queue again. Receiving
a notification does not reserve a frame for the caller.

`TLS_SET` records the calling task's FS base. A nonzero base must be in
writable user memory. A nonzero mapping must be an exact anonymous mapping
base containing the FS base, and transfers its lifetime to the task.
An owned mapping cannot be replaced or directly unmapped until the task is
reaped. Repeating the call with the same mapping is permitted. A mapping
already owned by another task returns `-EBUSY`. Invalid addresses return
`-EFAULT`. See [Thread-local storage](TLS.md).

`CONSOLE_READ_INTERRUPTIBLE` uses the same line editing and input routing as
`CONSOLE_READ`. A pending IPC message interrupts the read only while the
line is empty. The caller can receive the message and start another read.
Once a character has been entered, the kernel preserves the line until it is
submitted or erased. Sending IPC wakes a waiting interruptible console reader.

`TASK_CREATE_WITH_ARGS` has the same authority checks as `TASK_CREATE_WITH_CAPS`.
Its 520-byte descriptor contains a 32-bit count, a zero 32-bit reserved field,
and eight 64-byte NUL-terminated argument slots. The kernel supplies `argv[0]`
from the executable name. For this syscall, C entry points may declare
`int aether_main(int argc, char **argv, uint64_t parent)`. `argv[argc]` is null.
Older creation calls supply zero for `argc` and `argv`. The C startup code
passes the parent handle as the third argument. The argument storage lives above
the initial stack pointer and remains valid for the task's lifetime.

`WAIT_EVENT` blocks until a message arrives, a direct child exits, or the tick
deadline expires. Existing pending messages and unreaped exited children return
immediately. The caller must receive messages and reap children separately.
Zero performs a nonblocking check. Tick waits require the selected timer to be running.

`IPC_REVOKE` removes an explicit `IPC_GRANT` between two direct children of
the caller. Repeating the operation succeeds when the grant is already absent.
It returns `-EBADF` for invalid or non-child handles. Parent, child, and built-in
peer communication rights are unaffected. A revoked sibling cannot send through
that grant and `IPC_PEER_ALIVE` reports `-EBADF`.

The tick counter is monotonic modulo 2^64. It measures delivered timer interrupts and can lag wall time under emulation or when interrupts are masked. It is available to all tasks.

The three network calls require the task's `NET` right. Frames include the Ethernet header and exclude the frame check sequence. Send accepts 14 through 1514 bytes and waits for the VirtIO device to complete the transmit. Receive is nonblocking and returns `-EAGAIN` when no frame is available. The two receive outputs must be writable and must not overlap. A frame larger than the supplied capacity is discarded and returns `-E2BIG`. A zero capacity returns `-EINVAL`, a capacity above 1514 returns `-E2BIG`, and an invalid user range returns `-EFAULT`. Missing authority returns `-EACCES` before the kernel checks the buffers. An unavailable interface returns `-ENODEV`, and a device failure during an operation returns `-EIO`.

The current interface has one shared receive queue. Any task with `NET` can consume frames from it and send arbitrary Ethernet frames, including frames with a caller-selected source address. Grant this right only to trusted network services or diagnostic programs. No filtering, per-task queues, or transport sockets are provided by these calls.

`TASK_CREATE_WITH_RIGHTS` and `TASK_CREATE_WITH_CAPS` accept `NET=8` in the root-wide mask. A task can delegate it only if it already holds it. File capabilities cannot grant network access. The initial `init.aex` receives this right at boot. Legacy `TASK_CREATE` and ordinary `start` grant no network access. The sample shell's `start-net FILE` delegates only `NET` to the child.

`CONSOLE_WRITE` accepts at most 256 bytes. For non-empty writes, the kernel checks user-window bounds and every mapped page before reading any byte. All IPC messages are at most 64 bytes. Each task has a FIFO of eight messages. Receive calls validate writable destinations; the `*_FROM` variants also validate a distinct writable 8-byte sender-handle output. `IPC_RECEIVE` and `IPC_RECEIVE_FROM` are nonblocking and return `-EAGAIN` for an empty mailbox. The blocking variants sleep only the caller, then retry after an authorized sender places a message and wakes it. A nonblocking send to a full queue returns `-EAGAIN`. `IPC_SEND_BLOCKING` sleeps the caller until space is available, then rechecks the receiver, authority, and source range before copying. Revocation or receiver exit wakes blocked senders so they can return `-EBADF`. Multiple awakened senders compete for space without a fairness guarantee. An undersized receive returns `-E2BIG` and leaves the message queued. Zero-length messages are valid. Messages already queued remain readable after the sender exits. Receiver exit discards its queue. An unknown or unauthorized receiver handle returns `-EBADF`, an invalid user range returns `-EFAULT`, overlapping receive outputs return `-EINVAL`, and oversized requests return `-E2BIG`.

`IPC_GRANT` lets a task grant one of its direct children permission to send messages to another of its direct children. It does not grant receive authority, filesystem rights, or task-control rights; use a second grant for a reply channel. Grants are idempotent, with up to four receiver handles per sender task. Invalid or non-child handles return `-EBADF`, and a full grant table returns `-EAGAIN`. When a task exits, its handle is removed from all grant tables. This lets an AEX service manager start a server and client, grant only their IPC directions, pass the server handle to the client, and keep both processes without adding filesystem authority to either.

`IPC_PEER_ALIVE` reports only whether the caller still has an explicit send grant to the supplied live task. It does not reveal status for parent, child, built-in peer, or arbitrary task handles. When the target exits, the kernel revokes its grants before returning `-EBADF`; handles are not reused during the boot. A service can use this to notice an abruptly exited client and reclaim client-owned resources even if no further IPC arrives.

`CONSOLE_READ` validates the full writable destination before waiting for console input. It echoes characters, supports backspace, ends on CR/LF, and returns bytes without the line ending or a NUL terminator. Reaching capacity also returns the bytes collected. COM1 receive data arrives through IRQ4 and optional PS/2 keyboard data through IRQ1 into bounded kernel ring buffers. Keyboard scancodes are translated using the controller's set-1 translation to US ASCII; Shift, Caps Lock, Control, Backspace, Enter, Tab, navigation keys and F1–F5 are supported. F1–F5 are delivered only to a graphical input owner. When a visible graphics surface owns foreground focus, `CONSOLE_READ` continues to accept COM1 input but leaves PS/2 bytes for that surface. `INPUT_KEY_READ` is nonblocking: it returns a translated byte to the task with the most recently presented visible surface, `-EAGAIN` when the queue is empty, or `-EACCES` to a task without foreground focus. Destroying or exiting the foreground task exposes the next visible surface to input. If no byte is available from an input source, only the calling AEX task is blocked; another runnable task can run, and the kernel enters an interruptible idle loop if none is ready. Input interrupts wake a blocked console reader, which resumes the syscall and drains eligible buffered bytes. One active console reader is supported at a time. `AFS_LIST` returns newline-delimited names from the mounted root directory after checking its checksum, names, and each listed inode; insufficient capacity returns `-EIO`. `AFS_SPACE` requires the separate global `AFS_SPACE` right and copies a 24-byte structure containing total blocks, free blocks, block size, and a zero reserved field. Filename-scoped read capabilities do not grant volume metadata. `-EACCES` denies tasks without the global space right, `-EFAULT` reports an invalid output range, and `-EIO` reports an unavailable/unmounted filesystem. Counts are a snapshot and use the mounted AFS 4 KiB block size.

`TASK_WAIT` accepts any handle owned by the caller for an immediate child. It blocks the caller until that selected child exits, then resumes with the child's 64-bit exit value in `RAX`; the scheduler reclaims the child's mappings during the context switch. `TASK_STATUS` accepts the same set of owned immediate children and exposes an exit value in `RDX` while a child remains a zombie. `TASK_CHILDREN` lists only the caller's direct children, including exited children not yet reaped. Each 24-byte result contains the opaque handle, the `TASK_STATUS` state value, a zero reserved field, and a signed exit value (zero unless the child exited). Entries follow child-slot order. A capacity smaller than the current count returns `-E2BIG` and the required count in `RDX` without writing partial entries. Capacities above four return `-EINVAL`; a bad destination returns `-EFAULT`. A child disappears from the list when `TASK_WAIT` reaps it. This does not expose siblings, ancestors or system-wide process state. `TASK_SYSTEM_LIST` requires the separate `SYSTEM_TASKS=256` capability and returns up to 10 AEX processes, including exited tasks awaiting slot cleanup; each 88-byte record has an opaque handle, parent handle, state, byte-length and fixed 56-byte executable name, and exit status. It excludes kernel tasks and threads. A capacity smaller than the snapshot returns `-E2BIG` with the required count in `RDX`, without partial entries; capacity above 10 is invalid, and an invalid destination returns `-EFAULT`. Only boot `init.aex` starts with this capability. It may explicitly pass the capability through task creation with rights; children cannot acquire it by default, and revocation removes it from the selected child subtree. No owned children returns `-ECHILD` for `TASK_WAIT`; a handle that is not an owned immediate child returns `-EBADF`. Waiting is synchronous and has no timeout or cancellation.

`MEMORY_INFO` requires the same `SYSTEM_TASKS` system-information capability as `TASK_SYSTEM_LIST`. It copies one 16-byte snapshot: managed pages, free pages, free pages above 1 GiB, and normalized firmware-region count. Page values use 4 KiB units. The managed range is capped at the kernel allocator's current 4 GiB limit; this does not report memory above that limit, process working sets, or per-task usage. The desktop terminal exposes the snapshot through `free`; normal child applications receive `-EACCES` unless a parent explicitly delegates the capability.

`TASK_TERMINATE` accepts only an owned immediate-child handle. A READY or BLOCKED child is marked EXITED with exit value `-125` and remains a zombie until `TASK_WAIT` reaps it. For a RUNNING child on another CPU, the kernel records the request and retires the child at its next timer interrupt, syscall, or user fault. `TASK_WAIT` can wait for that transition. A child that already exited returns `1` without changing its exit value. Invalid or non-owned handles return `-EBADF`; a child in a state that cannot be terminated returns `-EBUSY`. Terminating a child detaches its own children, matching normal parent exit; live descendants continue without that parent, and already-exited descendants are reclaimed. This is process termination, not a signal or graceful shutdown request.

`SURFACE_CREATE` requires a ready GOP or VBE framebuffer and allows one surface per task, with dimensions from 1×1 through 640×400. It allocates a zero-filled kernel-owned pixel buffer and returns a non-reused opaque handle; no AEX receives a pointer to the framebuffer or kernel buffer. `SURFACE_UPDATE` copies from a fully validated user range into that buffer. Offset and length must be 4-byte aligned and stay within the surface; each update is capped at 64 KiB. Pixels are straight-alpha `0xAARRGGBB`. `SURFACE_PRESENT` makes the owned surface visible at signed 32-bit screen coordinates and composites visible task surfaces in presentation order, clipped to the framebuffer extent. `SURFACE_DESTROY` hides and releases it. Handles belonging to another task or stale handles return `-EBADF`; invalid dimensions or ranges return `-EINVAL`, oversized dimensions/updates return `-E2BIG`, unmapped update sources return `-EFAULT`, absent framebuffer returns `-ENODEV`, and allocation/composition failures return `-ENOMEM`/`-EIO`. Task exit and termination release owned surfaces automatically. BIOS graphics require a validated VBE linear framebuffer. The kernel routes translated keyboard and relative PS/2 mouse events to the foreground surface owner. The initial user-space window service reads that input and routes keys and pointer events to bounded windows over capability-granted IPC; the final surface composition remains in the kernel. The user-space compositor renders a pointer cursor, a title bar, drag-to-move and resize behavior. Shared pixel memory is not implemented.

`INPUT_KEY_READ` consumes one translated keyboard byte only when the caller owns the highest-order visible graphics surface. The kernel tags each PS/2 byte with the foreground owner at interrupt time, so a byte cannot migrate to another task if focus changes before it is read. The bounded ring holds up to 127 events; new translated bytes are dropped when it is full. The call returns the unsigned byte value directly in `RAX`; it does not block. A non-foreground task returns `-EACCES` without consuming queued input. With focus but no queued key, it returns `-EAGAIN`. Events queued for a task are discarded when it exits. The input stream uses translated set-1 US ASCII and the non-ASCII F1–F5 values defined in `userspace/include/input_keys.h`. Key-up events, raw scan-code delivery, and multiple keyboard layouts are not implemented. Mouse input uses the separate `INPUT_MOUSE_READ` call.

`INPUT_MOUSE_READ` is a nonblocking read for the foreground surface owner. It copies one 8-byte event containing signed relative X/Y deltas, a button bitmask (`1` left, `2` right, `4` middle, `8` side, `16` extra), signed wheel delta, and two zero reserved bytes. Positive X moves right; positive Y moves down; positive wheel delta means wheel-up. The PS/2 driver negotiates four-byte IntelliMouse packets and normalizes the PS/2 wheel sign. The event is tagged with the focused owner when the first byte of its PS/2 packet arrives. It returns `-EACCES` to a task without focus, `-EFAULT` for an invalid or read-only destination, and `-EAGAIN` if no event is queued or the optional auxiliary device is unavailable. Its bounded ring holds up to 63 events and drops new events when full; task exit discards that task's queued mouse events. Host packet tests and UEFI QEMU checks pass; the latter verify wheel-up reaches a foreground AEX through this syscall and a window client through compositor IPC. Absolute/tablet devices and USB mouse wheel input are not implemented.

`TASK_CREATE` accepts a 1–56 byte root-level AFS filename without a NUL or slash and creates a child with no AFS rights. `TASK_CREATE_WITH_RIGHTS` accepts the same filename and an explicit root-wide rights mask in `RDX`: `AFS_READ=1`, `AFS_WRITE=2`, `AFS_EXECUTE=4`, `NET=8`, `AFS_RENAME=16`, `AFS_DELETE=32`, and `AFS_SPACE=64`. `AFS_READ` also grants directory listing; `AFS_EXECUTE` allows launching any root-level AEX. `TASK_CREATE_WITH_CAPS` accepts the same global mask plus up to eight file-scoped descriptors at `R10`; `R8` is the descriptor count. Each descriptor is exactly 64 bytes: a 56-byte root filename at offset 0, a 32-bit name length at offset 56, and a 32-bit operation mask at offset 60. Bytes after the name through offset 55 must be zero. Descriptor operation bits use the same AFS READ/WRITE/EXECUTE/RENAME/DELETE values, but apply only to that exact name. A named READ does not grant `AFS_LIST`; named EXECUTE allows launching only that AEX name. A write capability may create or replace the named root file, and replacement does not change the capability because it is bound to the filename. Duplicate names and unknown bits return `-EINVAL`; requests exceeding the caller's global or named rights return `-EPERM`; executing an AEX without global or matching named EXECUTE authority returns `-EACCES`. The kernel validates and copies the whole table before creating a READY child in a separate address space. Root-wide rights can only be delegated from the caller's root-wide rights; file-scoped rights can only be delegated for the same name and operation. The returned 64-bit handle is opaque and monotonically allocated during this boot. Each task may own up to four direct children, including exited children not yet reaped; ten AEX slots are available in the fixed twelve-slot pool. Each AEX still obeys the image limits: 256 KiB code, 256 KiB data+BSS, and 1–8 stack pages. Invalid user memory returns `-EFAULT`, a long name returns `-E2BIG`, malformed names return `-EINVAL`, a missing file returns `-ENOENT`, an invalid AEX returns `-ENOEXEC`, allocation failure returns `-ENOMEM`, and a full pool or four-child quota returns `-EAGAIN`. If a parent exits first, its child continues and loses its parent IPC capability.

`AFS_READ` and `AFS_WRITE` accept 1–56 byte root-level names with no embedded NUL, slash, `.` or `..`. Global `AFS_READ` permits reads of every root file and `AFS_LIST`; a named READ capability permits only that file. Global `AFS_WRITE` permits writes to every root file; a named WRITE capability permits only that filename. A denied operation returns `-EACCES` before inspecting its data buffer. The kernel-loaded initial `init.aex` is the authority root and starts with global read, write, execute, rename, delete, and network rights. Legacy `TASK_CREATE` grants no rights; `TASK_CREATE_WITH_RIGHTS` delegates a subset of global rights, and `TASK_CREATE_WITH_CAPS` can delegate rights for up to eight exact root filenames. Named capabilities do not reveal the directory listing. Path operations also support the exact-path capability described below. Each task can hold up to eight filename-scoped capabilities. Reads take a 64-bit offset and at most 64 KiB of destination capacity; reads past EOF return zero bytes. Writes create or replace a root file with at most 64 KiB of user data and use AFS copy-on-write plus the journal. Writes require a mounted writable AFS volume and a writable block backend with flush support. Invalid names return `-EINVAL`, bad user ranges return `-EFAULT`, and oversized requests return `-E2BIG`. A failed filename lookup returns `-ENOENT`; failures after a successful lookup, mount errors, and failed writes return `-EIO`. A read can return `-EAGAIN` if an AFS write, rename, delete or mount changes the filesystem while it is waiting. Its destination may already contain a prefix of the requested data. Retry the whole read if a consistent result is required. Empty writes create or truncate a file. Normal startup attempts this path when a supported VirtIO block device with a valid AFS volume is attached.

The current task service starts two built-in ring-3 test tasks with separate address-space roots. The kernel gives each task its peer handle in `R12`; send checks that handle against the sender's configured peer. The test verifies a bad handle, an unmapped send range, an oversized send, a two-way message exchange, cooperative yield, task exit, and successful release of task page tables and user code/stack frames. A bounded kernel task API can also load AEX v1 programs from a mounted AFS volume into independent address spaces. The BIOS QEMU AFS test loads smoke, parent/child, and filesystem AEX programs. It checks initialized data and zeroed BSS, child creation and IPC, ring-3 file create/read, EOF and error returns, cleanup, and rejects a checksum-damaged image. `make blocking-ipc-test` verifies a server blocks on an empty mailbox and resumes after its child sends. `make ipc-service-test` verifies an AEX manager grants sibling-only IPC directions, gives the client the server handle, and completes a blocking request/reply while checking sender handles. The host then validates the ring-3-created file after a second boot.

The scheduler runs user tasks on available CPUs during normal AFS sessions and switches on yield, wait, blocking IPC receive, exit, or 100 Hz timer ticks. Kernel dispatch is serialized by a global lock. See [SMP](SMP.md) for the scheduling and address-space limits. If a task yields while it is the only runnable task, it resumes itself. The fixed task pool reuses dead slots after cleanup; live handles are not reused during a boot. Parent and child can send bounded messages to each other through their handles; a parent can grant send-only IPC capabilities between its direct children. `IPC_RECEIVE_FROM` reports the sender handle for request/reply protocols, and blocking receive sleeps only its caller. Each task has an eight-message FIFO. Blocking senders wake when a message is removed, their grant is revoked, or the receiver exits. Device interrupts are routed to the bootstrap CPU. AFS reads can block the calling task while a block request is outstanding. Other tasks continue running. MSI-X wakes the waiter on modern devices, while the bootstrap timer polls devices without MSI-X. Root directory and inode lookups use the mounted metadata cache. Nested directory traversal reads blocks synchronously. Ring-3 data and journal writes and flushes wait task-locally. Mount, recovery and kernel-only data reads still wait under the kernel lock. A read has a 1000-tick wait limit. Normal startup attempts to mount AFS and launch the root `init.aex`; a missing block device, invalid volume, or absent init file returns to the kernel console path. The included initial shell supports `help`, `version`, `ls [PATH]`, `cat PATH`, `mkdir PATH`, `rename OLD NEW`, `rm PATH`, `run <root-aex>`, concurrent `start <root-aex>`, `status`, `reap`, `wait [N]`, `stop N`, and `exit`. `make user-session-test` checks these process controls with a running child and an exited child; `make afs-mount-test` verifies that a child cannot terminate its parent. `make preemption-test` verifies CPU-bound scheduling in BIOS QEMU. See [AEX v1](AEX_V1.md) for executable format limits.

See [User threads](THREADS.md) for shared address-space ownership, stack guards, joining and current limitations.

See [Dynamic user memory](USER_MEMORY.md) for mapping ownership and the C allocator.

See [Synchronization](SYNCHRONIZATION.md) for futex and mutex semantics.

## Storage scheduling

A ring-3 `AFS_WRITE` copies the source into kernel-owned memory before waiting. Data-block writes, journal writes and flushes suspend only the caller. Other AFS calls and executable loads wait until the transaction finishes. Terminating a writer before the prepared header is submitted discards the transaction. After submission the kernel finishes publication independently. An I/O failure during publication can leave the write committed. The next filesystem call attempts journal recovery before proceeding.

## AFS paths

Calls 48–53 accept root-relative or absolute paths up to 912 bytes. Each
component is 1–56 bytes, with at most 16 components. `/` names the root for
listing. Empty components, trailing slashes, ASCII control bytes, `.` and `..` are invalid.
Listing returns newline-delimited names, with a trailing slash on directory
names. The destination capacity is at most 4096 bytes. Read and write
transfers are limited to 64 KiB per call.

Path read requires READ for that path. Listing requires global READ and
directory creation requires global WRITE. File writes require WRITE for the
path. Rename requires RENAME or WRITE for both paths. Delete requires DELETE
for the path. Global rights and matching scoped capabilities satisfy these
checks. A filename-scoped capability also matches its root-level path.
Rename rejects an existing destination and can move files and directories
between parents. Directory moves reject cycles and paths exceeding the
16-component limit with `-EINVAL`. Delete accepts empty
directories and returns `-ENOTEMPTY` for a nonempty directory. Reading a
directory returns `-EISDIR` and traversing through a file returns
`-ENOTDIR`. An I/O error after journal preparation can leave the outcome
uncertain until recovery.

`TASK_CREATE_WITH_PATH_CAP` creates a child with one exact-path capability
and no global rights. Its mask may contain READ, WRITE, RENAME and DELETE.
The caller must have EXECUTE for the root AEX and each requested right for
the path. An optional leading slash is normalized. Paths containing empty
components, dot components or control bytes are rejected. The capability
follows the path name, including after replacement or deletion. It grants
neither directory listing nor access to siblings. Threads share their
parent task's capability. `make afs-path-cap-qemu-test` checks isolation
and persistence under BIOS and UEFI.

## Fullscreen desktop surfaces

`SURFACE_FULLSCREEN` enables an opaque 640×400 logical surface that fills
the framebuffer. A fullscreen surface must be presented at (0, 0). The
kernel scales logical pixels to the firmware framebuffer with nearest
neighbor sampling. Other graphics surfaces are composed in logical
coordinates while fullscreen is active. The caller must own the handle.
An invalid handle returns `-EBADF` and an invalid mode, size or position
returns `-EINVAL`.

For a single fullscreen surface, updates accumulate a damage rectangle.
Presentation copies that rectangle to the framebuffer. With additional
visible surfaces the kernel composes the layers before scaling. Disabling
fullscreen restores the ordinary surface coordinate space.

## Captured console output

`TASK_CREATE_CAPTURE` uses the same rights checks as
`TASK_CREATE_WITH_RIGHTS`. Its optional argument descriptor has the same
layout as syscall 33. Console writes by the created task enter a 4096-byte
buffer. Writes return the number of bytes accepted. After an overflow,
`TASK_CAPTURE_READ` returns `-E2BIG` once the buffered bytes have been
drained. Only the immediate parent can read the buffer. Drain it before
`TASK_WAIT` releases the child. Threads do not inherit capture.

## Captured input

A task created with `TASK_CREATE_CAPTURE` reads `CONSOLE_READ` and
`CONSOLE_READ_INTERRUPTIBLE` from a private 512-byte input queue. It does
not consume COM1 or keyboard input and the kernel does not echo its input.
The creating parent can enqueue up to 256 bytes per `TASK_INPUT_WRITE`.
A write is atomic with respect to the queue and returns `-EAGAIN` when
there is insufficient space. A zero-length write closes the input stream.
After queued bytes are consumed, reads return the bytes already collected,
then zero on subsequent reads. Writes after closure return `-EINVAL`.
Only the immediate parent may write to the stream. Input wakes a child
blocked in a console read. Child threads do not inherit the stream.

## Streaming task I/O

`TASK_CREATE_STREAM` uses the same creation and rights checks as
`TASK_CREATE_CAPTURE`. Its console output uses a 4096-byte queue. When
the queue is full, the writer sleeps and retries after the immediate parent
drains it with `TASK_CAPTURE_READ`. Parent exit wakes blocked writers with
a broken-stream error. The parent supplies input through `TASK_INPUT_WRITE`
and closes it with a zero-length write.

`TASK_STREAM_READ` reads raw bytes from the calling task's private input
queue. It waits for data or closure and returns zero after the queue has
drained. The destination must be writable and the capacity must be 1–256
bytes. Threads do not inherit these streams.

## Revoking task rights

Syscall 61, TASK_REVOKE_RIGHTS, removes selected rights from a direct child
and every descendant in its task subtree. It supports AFS READ, WRITE,
EXECUTE, RENAME, DELETE, SPACE and NET. Each requested AFS bit is removed from
root-wide, filename-scoped and exact-path grants throughout the subtree. The
caller must hold every requested right, and the direct child must currently
hold each one. The entire mask is validated before changes are made. An empty
mask or unknown bit returns -EINVAL. A non-child handle returns -EBADF. A
right the caller cannot revoke returns -EPERM. A right the child does not hold
returns -EACCES. Revocation does not stop the child.

make afs-revocation-qemu-test checks a live process tree under BIOS and UEFI
with global, filename-scoped, path-scoped and network rights.
