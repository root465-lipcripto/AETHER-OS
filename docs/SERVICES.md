# AETHER services

## Optional supervised services

Build the supervisor with

```sh
make service-supervisor
```

Install the image in the AFS root as `supervisor`. Add `supervisor` to
`services.cfg` and place its configuration in `supervisor.cfg`. Each line has
the form `[name=]image|policy|rights|cap:filename:rights|argument...`, for example

```text
worker=reporter|on-failure|none|daily report
monitor|always|net|cap:ipv6-iid.key:read
```

Each `cap:` field grants a file-scoped AFS right to that exact root filename;
supported rights are `read`, `write`, `execute`, `rename`, and `delete`, joined
with `+`. Multiple capability fields are allowed, with unique filenames. A
capability does not grant directory listing or access to sibling files. The
supervisor uses the kernel capability-and-arguments task creation ABI, so
arguments and file capabilities can be combined. The kernel still requires
the supervisor to hold every delegated right.

The executable names must exist in the AFS root. An optional service name lets
multiple instances use the same executable. Controls and logs use the service
name, which must be unique. Arguments may contain spaces.
The separator `|` and newlines cannot appear inside an argument. The file is
limited to 1024 bytes, four distinct service names, eight file capabilities,
and eight arguments of at most 63 bytes each per service. Empty lines are
ignored. Invalid configuration prevents startup. Policies are `never`,
`on-failure`, and `always`. Rights are
`none`, `read`, `net`, or `read+net`. Read grants access to all root files and
net grants raw network access. Choose these rights only for trusted programs.

Init grants the supervisor global read, execute, and network rights so it can
delegate the configured rights. Its write access is limited to `supervisor.log`.
The log records lifecycle events with timer ticks and retains up to 4096 bytes,
discarding the oldest complete lines. It persists across reboots. Application
stdout is sent to the console and is not captured in the lifecycle log.

After a rapid exit or failed start, retrying services wait 1, 2, 4, 8, and 16
seconds. A sixth consecutive failure or rapid exit under `always` reaches the
retry limit. Running for ten seconds resets the retry count on exit. The
supervisor also retries resource exhaustion according to the selected policy.
The system-wide task pool and the four-child limit can prevent a launch.

The shell accepts `svc status`, `svc stop NAME`, `svc start NAME`,
`svc restart NAME`, `svc shutdown`, and `svc boot`. The `start`, `stop`, and
`restart` names use the shell's bounded single- or double-quoted lexer and
backslash escapes; each command requires exactly one name of at most 56 bytes.
Shutdown terminates and
reaps managed children. Use `reap` in the shell after shutdown before booting
the supervisor again. Status and errors appear on the console. The supervisor
accepts control messages only from its parent. Services do not yet have a
general name registry or automatic IPC connections. If the supervisor itself
is forcibly stopped, the kernel detaches its children, so use `svc shutdown`
for an orderly stop.

`make service-config-test` checks the configuration parser. `make services-qemu-test`
boots BIOS QEMU, checks argument delivery and permission denial, exercises
manual control and retry exhaustion, and checks the current log after reboot.
`make services-uefi-qemu-test` runs the scoped file-capability fixture after
booting the UEFI image under OVMF. Both targets test malformed argument
descriptors, maximum-size arguments, and event wakeups through a separate
ring-3 probe.

## Service discovery and connections

The optional `supervisor.acl` file lists permitted connection initiators and
targets, one `client|server` pair per line. Names refer to the service names in
`supervisor.cfg`. An absent or empty file denies all discovery and connections.
Unknown names, duplicate pairs, and self-connections reject the ACL at startup.
The file is limited to 1024 bytes. For example

```text
resolver-client|resolver
```

An authorized service uses the parent handle passed to `aether_main` and the
helpers in `userspace/include/service_registry.h`. `LOOKUP` returns the live
target handle without granting IPC. `CONNECT` grants both sibling directions
and returns the target handle. `DISCONNECT` removes both grants. Only the
configured initiator can request these operations. Unknown and unauthorized
names return `-EACCES`, and an unavailable target returns `-EAGAIN`.

Requests and replies are 64-byte messages. Send with
`aether_registry_request`, retry `-EAGAIN` when the supervisor mailbox is full,
and validate replies with `aether_registry_reply_valid` using the sender from
`IPC_RECEIVE_FROM`. Keep one request outstanding per service. Dispatch other
messages by sender and type when using a shared mailbox. The supervisor retries
delivery for up to one second when a recipient mailbox is full. A client should
set its own timeout and retry after a lost reply.

When either service stops or exits, the supervisor removes the connection.
Handles change on restart. Use a fresh `CONNECT` after `IPC_PEER_ALIVE` reports
`-EBADF` or a send fails with that error. Grants allow messages in both directions
and remain subject to the kernel's eight-message queue limit. The QEMU service
test covers denied lookup, lookup without send authority, bidirectional traffic,
revocation, and reconnection after a server restart.

## Startup list

When the kernel launches `init.aex`, init looks for the optional root-level AFS file `services.cfg`. Each non-empty line names one root-level AEX program to start. For example:

```text
logger.aex
monitor.aex
```

The file is limited to 256 bytes and init can retain at most four unreaped child handles. A name must be 1–56 bytes and satisfy the AFS root-name rules. Blank lines are ignored; arguments, comments, and nested paths are not supported. LF and CRLF line endings are accepted. An absent file is treated as an empty service list. A file larger than 256 bytes is rejected before any service is launched.

Init starts entries in order before displaying its prompt. Repeated names start separate instances. Ordinary entries are created with legacy `TASK_CREATE` and receive no AFS rights. The exact `compositor` entry receives read access to `desktop.cfg` and a parent control channel for [desktop settings](DESKTOP.md). A failed entry prints `service entry skipped` and init continues with later entries. A valid entry prints `service started`. `status` prints each retained child index and its `READY`, `RUNNING`, `BLOCKED`, or `EXITED` state. It samples handles one at a time, so output is not an atomic snapshot. `reap` checks those handles and calls `TASK_WAIT` only for children already in `EXITED`, removing their handles and returning immediately for active children. `wait N` blocks for and reaps the child currently shown at index N in `status`, keeping other handles; bare `wait` waits for and reaps every remaining child handle, including services loaded from this file, and prints `no children` when the list is empty. `stop N` terminates and reaps one listed direct child; if it already exited, init reports that state. The same commands apply to services and interactive `start <aex>` children, all of which share the four-handle limit.

The shell also provides `start-read <aex>` for a process that needs to inspect AFS. It grants only the global read bit: this permits root listing and file reads but denies writes and executable creation. Ordinary `start <aex>` remains default-deny. The `file-manager.aex` example uses this path; launching it with ordinary `start` fails its directory-list request, while `start-read file-manager.aex` opens the windowed browser. Its keyboard controls are `j`/`k` to move, Enter to read the selected file, and `q` to close. The AFS rights check is exercised by the UEFI compositor QEMU test, including a denied write attempt.

## IPC service channels

An AEX manager can create a server and client as direct children, then use `IPC_GRANT` to permit one child to send to its sibling. Each direction needs its own grant. The manager can pass the server's opaque task handle to the client through the existing parent-child IPC channel. The client uses `IPC_SEND`; the server can block in `IPC_RECEIVE_BLOCKING_FROM`, which returns the sender handle alongside the request, and reply through the separately granted reverse direction. Grants do not confer AFS rights and are removed when their target task exits. This path is covered by `make ipc-service-test`.

Each task can queue eight messages of at most 64 bytes each. Blocking sends wait for space, and nonblocking sends return `-EAGAIN` when the queue is full. Sender identity is available only through the `*_FROM` receive calls. The optional supervisor provides name discovery for its own services. The kernel does not provide a global registry or environment block.

## Compositor service prototype

`userspace/compositor_service.c` is a ring-3 window service built with `scripts/build-aex-c.sh`. Add the exact root-level AEX name `compositor` to `services.cfg` to start it through regular `init.aex`. When the shell launches an AEX with `start FILE`, init grants send authority in both directions between that client and the configured compositor, then sends the compositor's opaque task handle as the client's initial 8-byte parent message. The reusable freestanding C interface is in `userspace/include/window_client.h`; it connects from that bootstrap message, exchanges requests and replies while buffering interleaved input events, and exposes open/fill/move/resize/close/event helpers. An application that does not use the window service should ignore or consume the optional bootstrap message before using IPC itself. Ordinary `start` clients retain no AFS rights. The configured compositor receives read access to `desktop.cfg` only. The `settings` command launches the settings client with read/write access to that file and registers its task handle with the compositor. The service owns a 640x400 kernel-buffered surface and up to four bounded 120x120 content windows. `OPEN` width/height are client-area pixels and its x/y place the outer frame; `FILL_RECT` coordinates are local to the content area; `RESIZE` width/height are target client-area dimensions. Each rendered window has a one-pixel border and a 16-pixel title bar labeled `AETHER`; the title bar color shows focus. A left-button press on a title bar raises and focuses the window, then holds a drag capture until release and moves the frame while clamping it to the surface. It accepts version-1 `OPEN`, `FILL_RECT`, `MOVE`, `RESIZE`, or `CLOSE` requests over the granted sibling IPC channels, checks sender ownership, clips damage to display bounds, blends straight-alpha ARGB pixels in user space, and updates only the affected rectangle before presenting. Its AEX uses 256 KiB of data+BSS to hold the four pixel buffers.

The first opened window receives initial keyboard focus. The compositor draws an 8x10 black-and-white pointer above the windows. Relative PS/2 mouse events update a bounded 640x400 pointer position and are sent to the topmost window under that position; a left-button press raises and focuses the hit window. IntelliMouse wheel packets are propagated as signed `wheel_delta` values to clients, with positive values denoting wheel-up. UEFI QEMU tests verify wheel delivery through the syscall and window IPC paths. Pressing the bottom-right 8x8 frame grip captures a resize until release, clamping client dimensions between 16 pixels and the window/surface limits. Clients may request `RESIZE` with a target content width and height; invalid dimensions or sizes beyond the available display area return `-EINVAL` and leave the window unchanged. Pixel storage uses a fixed maximum-width row stride so shrinking preserves the overlapping area and clears removed pixels; growing starts the newly exposed area transparent. Moving or resizing repaints the affected frame bounds. Translated key bytes go to the focused window's owner. Version-1 events report focus gain/loss, key bytes, or mouse position, relative movement, button state, and wheel delta for a window slot. Focus state is retained per window and coalesced to its latest value while that client's IPC queue is busy; the separate 16-event input queue may drop new input events when it fills. `make uefi-compositor-service-test` checks cursor/window pixels, title-bar drag, pointer and IPC resize, invalid-size rejection, shrink/regrow and exposed content, focus transitions, QMP mouse/key delivery, redraw pixels, abrupt-client cleanup, service stop, and session shutdown.

This service provides the desktop compositor. The startup list does not provide a general service registry: `compositor` and `supervisor` are recognized by init, and `start FILE` sends its handle to every AEX launched while it is active. Clients should send `CLOSE` before exiting; if they exit abruptly, the service detects the kernel's revoked IPC grant, closes their windows, and repaints the exposed area. Focus delivery, title-bar dragging, pointer resizing, client-requested resizing, cursor repaint, and client cleanup are covered in QEMU. The C client header is a compact synchronous API and does not provide rendering widgets or asynchronous dispatch. Damage regions keep old/new window and cursor bounds separate, merge pairs only when their combined bounding box is no more expensive than independent updates, and present once per batch; pixel-work benchmarks remain open. Each damaged row is composed into a 640-pixel buffer and submitted in one contiguous surface update (or fewer pixels for narrow damage); the service remains limited by AEX data/BSS and surface-update syscall limits. The kernel still composites each task-owned surface onto GOP, and its console may draw over those pixels. BIOS has no GOP surface path. The test is QEMU/OVMF evidence, including the emulated AMD EPYC-v4 profile when selected; no physical AMD display has been tested.

## Current limits

The `services.cfg` startup list itself has no restart policy or argument support.
Use the optional supervisor above for those features. Environment variables and
a general shutdown policy for init's other children remain unimplemented.
If init exits while a child is still running, the kernel detaches that child.

`make user-session-test` checks the empty-list path, two configured entries, continuation after a missing executable, rejection of a 257-byte configuration, reaping of exited children, a nonblocking reap while a CPU-bound child remains active, selected-child waiting while another child remains active, process termination, and rejection of a child attempt to terminate its parent in BIOS QEMU. These are emulator checks; physical AMD hardware has not been tested.
