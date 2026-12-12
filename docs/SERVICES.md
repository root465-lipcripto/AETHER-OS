# AETHER services

## Startup list

When the kernel launches `init.aex`, init looks for the optional root-level AFS file `services.cfg`. Each non-empty line names one root-level AEX program to start. For example:

```text
logger.aex
monitor.aex
```

The file is limited to 256 bytes and init can retain at most four unreaped child handles. A name must be 1–56 bytes and satisfy the AFS root-name rules. Blank lines are ignored; arguments, comments, and nested paths are not supported. LF and CRLF line endings are accepted. An absent file is treated as an empty service list. A file larger than 256 bytes is rejected before any service is launched.

Init starts entries in order before displaying its prompt. Repeated names start separate instances. Each process is created with legacy `TASK_CREATE`, so it receives no AFS read, write, list, or execute rights. A failed entry prints `service entry skipped` and init continues with later entries. A valid entry prints `service started`. `status` prints each retained child index and its `READY`, `RUNNING`, `BLOCKED`, or `EXITED` state. It samples handles one at a time, so output is not an atomic snapshot. `reap` checks those handles and calls `TASK_WAIT` only for children already in `EXITED`, removing their handles and returning immediately for active children. `wait N` blocks for and reaps the child currently shown at index N in `status`, keeping other handles; bare `wait` waits for and reaps every remaining child handle, including services loaded from this file, and prints `no children` when the list is empty. `stop N` terminates and reaps one listed direct child; if it already exited, init reports that state. The same commands apply to services and interactive `start <aex>` children, all of which share the four-handle limit.

## IPC service channels

An AEX manager can create a server and client as direct children, then use `IPC_GRANT` to permit one child to send to its sibling. Each direction needs its own grant. The manager can pass the server's opaque task handle to the client through the existing parent-child IPC channel. The client uses `IPC_SEND`; the server can block in `IPC_RECEIVE_BLOCKING_FROM`, which returns the sender handle alongside the request, and reply through the separately granted reverse direction. Grants do not confer AFS rights and are removed when their target task exits. This path is covered by `make ipc-service-test`.

The mailbox limit is one message of at most 64 bytes. Sender identity is available only through the `*_FROM` receive calls; there is no general service-name registry, queued transport, arguments, or environment block yet.

## Compositor service prototype

`userspace/compositor_service.c` is a ring-3 window service built with `scripts/build-aex-c.sh`. Add the exact root-level AEX name `compositor` to `services.cfg` to start it through regular `init.aex`. When the shell launches an AEX with `start FILE`, init grants send authority in both directions between that client and the configured compositor, then sends the compositor's opaque task handle as the client's initial 8-byte parent message. An application that does not use the window service should ignore or consume this optional bootstrap message before using IPC itself. Both processes retain no AFS rights from these launches. The service owns a 640x400 kernel-buffered surface and up to four bounded 32x32 windows. It accepts version-1 `OPEN`, `FILL_RECT`, `MOVE`, or `CLOSE` requests over the granted sibling IPC channels, checks sender ownership, clips damage to display bounds, blends straight-alpha ARGB pixels in user space, and updates only the affected rectangle before presenting.

The first opened window receives initial keyboard focus. The compositor draws an 8x10 black-and-white pointer above the windows. Relative PS/2 mouse events update a bounded 640x400 pointer position and are sent to the topmost window under that position; a left-button press raises and focuses the hit window. Moving the pointer repaints its previous and new bounds without modifying window pixel storage. Translated key bytes go to the focused window's owner. Version-1 events report focus gain/loss, key bytes, or mouse position, relative movement, and button state for a window slot. Focus state is retained per window and coalesced to its latest value while that client's one-slot IPC mailbox is busy; the separate 16-event input queue may drop new input events when it fills. `make uefi-compositor-service-test` checks the initial cursor pixels, cursor movement and old-position restoration, starts two overlapping clients, injects a QMP click, and verifies that the old owner receives focus loss and the newly raised owner receives focus gain; it also checks QMP mouse/key delivery, redraw pixels, abrupt-client cleanup, service stop, and session shutdown.

This is an integrated service and protocol prototype, not yet a desktop compositor. The startup list does not provide a general service registry: `compositor` is the one named service recognized by the shell, and `start FILE` sends its handle to every AEX launched while it is active. Clients should send `CLOSE` before exiting; if they exit abruptly, the service detects the kernel's revoked IPC grant, closes their windows, and repaints the exposed area. Focus delivery, cursor repaint, and client cleanup are covered in QEMU. There is no title bar, resize, general client library, or overlap/damage-region optimization. Each damaged row is composed into a 640-pixel buffer and submitted in one contiguous surface update (or fewer pixels for narrow damage); the service remains limited by AEX data/BSS and surface-update syscall limits. The kernel still composites each task-owned surface onto GOP, and its console may draw over those pixels. BIOS has no GOP surface path. The test is QEMU/OVMF evidence, including the emulated AMD EPYC-v4 profile when selected; no physical AMD display has been tested.

## Current limits

This is a startup list, not a complete service manager. It does not pass arguments or environment variables, restart failed services, track per-service state after reaping, or retain logs. Diagnostics go to the serial console. If init exits while a child is still running, the kernel detaches that child; there is no shutdown policy yet.

`make user-session-test` checks the empty-list path, two configured entries, continuation after a missing executable, rejection of a 257-byte configuration, reaping of exited children, a nonblocking reap while a CPU-bound child remains active, selected-child waiting while another child remains active, process termination, and rejection of a child attempt to terminate its parent in BIOS QEMU. These are emulator checks; physical AMD hardware has not been tested.
