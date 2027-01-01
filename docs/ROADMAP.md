# AETHER OS roadmap

This roadmap describes a staged path toward a usable independent operating system. A feature moves to **implemented** only when source exists and its acceptance checks have passed. Physical-hardware support is not inferred from a successful emulator run.

## Milestone 0 — Bootstrap proof of life

**Status: built and booted in QEMU; physical-hardware verification pending.**

- [x] Custom BIOS stage 1 and stage 2.
- [x] Load a freestanding x86-64 kernel without GRUB or a host OS loader.
- [x] Check long mode, PAE, and 2 MiB page support before switching modes.
- [x] Enter 64-bit mode and show kernel/CPU information through VGA text memory.
- [x] Produce a raw disk image and validate its boot signature and layout.
- [x] Emit a minimal serial marker at kernel entry for machine-readable smoke tests.
- [x] Boot under QEMU and capture a passing COM1 serial smoke test.
- [x] Verify generated GPT images and document removable-media preparation and evidence collection for physical testing. See [Hardware testing](HARDWARE_TESTING.md).
- [ ] Boot on a physical AMD-based machine (after safe test-media workflow exists).

## Milestone 1 — Modern firmware and observable boot

**Status: the UEFI kernel handoff boots in QEMU/OVMF; broader acceptance remains open.**

- [x] Build a separate AetherBoot UEFI x86-64 application and FAT EFI System Partition image.
- [x] Read and validate a versioned kernel image header, exact bounds, and accidental-corruption hash.
- [x] Reject empty, truncated, and altered kernel files in QEMU/OVMF before the handoff.
- [x] Pass a versioned boot-information structure.
- [x] Obtain, preserve, validate, and report conventional-memory descriptors from the UEFI memory map.
- [x] Report firmware mode and CPU vendor over serial.
- [x] Define stable machine-readable boot failure codes. See [Boot failure records](BOOT_FAILURES.md) for tested cases and remaining coverage.
- [x] Hand off validated UEFI GOP metadata and draw the initial kernel status console in the framebuffer; retain VGA text output as the BIOS fallback.
- [x] Keep the BIOS image for compatibility and BIOS-only regression testing.

**Acceptance so far:** QEMU/OVMF boots the kernel, validates boot-info v4 and a 1280x800 BGRX8 GOP framebuffer, renders the initial status console, and rejects empty, truncated, and altered kernel files. `make boot-failure-test` mutates every kernel-header field and checksum under BIOS and UEFI, checks short, empty and missing files, and injects UEFI page/pool allocation, `GetMemoryMap`, and `ExitBootServices` failures. It verifies stable error codes, rejects persistent exit failure before kernel entry, and forces one stale memory-map key before a successful retry into the kernel. Host tests reject malformed framebuffer extents, stride, formats, alignment, and ranges. Repeated clean normal boots and physical firmware behavior remain open. `make uefi-test` validates the regular loader, and `make firmware-secureboot-qemu-test` verifies OVMF accepts the provisioned signed loader and rejects its unsigned counterpart. BIOS QEMU also rejects an altered embedded kernel before the jump.

## Milestone 2 — CPU foundation

**Status: GDT/TSS/IDT path, central BSS initialization, kernel-owned page tables, CR0.WP, and diagnostic exception panic implemented. Targeted QEMU coverage passes for `#UD`/`#DE`, `#PF`, and `#DF`/IST on BIOS+UEFI.**

- [x] Define the supported x86-64 baseline and CPUID policy. Decode AMD topology when advertised and verify fallback on BIOS and UEFI. See [CPU identification](CPU.md).
- [x] Install an AETHER GDT, TSS, IDT exception gates, and dedicated double-fault IST stack.
- [x] Clear the linker-defined BSS before selecting the kernel stack.
- [x] Report deliberate invalid-opcode and divide-error exceptions with register context over COM1 in BIOS and UEFI QEMU.
- [x] Report a page fault and CR2 value in BIOS QEMU.
- [x] Trigger a double fault in BIOS QEMU and confirm its frame is on the dedicated IST stack.
- [x] Replace reliance on inherited firmware page tables with a kernel-owned identity map and verify `#PF`/`#DF` delivery plus IST under OVMF.
- [x] Install an IRQ0 gate, remap the 8259 PIC, and program PIT channel 0 at 100 Hz; later enable only COM1 IRQ4 in the normal AFS session.
- [x] Preempt runnable ring-3 tasks on PIT ticks and validate CPU-bound parent/child progress ordering in BIOS QEMU.
- [x] Install the COM1 receive IRQ4 gate, buffer serial input in the kernel, and verify received bytes in the BIOS QEMU shell test.
- [x] Add a calibrated xAPIC periodic timer with a legacy PIT/PIC fallback, and verify preemption on BIOS and UEFI in QEMU.
- [x] Route keyboard, serial and optional PS/2 mouse interrupts through the I/O APIC using MADT overrides, with validated fallback and rollback.
- [x] Discover and validate RSDP, RSDT/XSDT and MADT tables, retaining bounded processor, I/O APIC and interrupt override records without writing firmware tables.
- [x] Start enabled secondary processors in long mode with private GDT/TSS, stacks and local timer interrupts. See [SMP](SMP.md).
- [x] Schedule private user tasks on secondary processors with per-CPU task state, serialized kernel dispatch and CR3 refresh on kernel entry. See [SMP](SMP.md).
- [x] Add synchronous xAPIC TLB shootdowns, active-root tracking and QEMU tests of shared kernel and user mappings. See [SMP](SMP.md).
- [x] Expose shared address spaces through a thread API with explicit ownership and lifetime rules. See [User threads](THREADS.md).
- [x] Provide guarded anonymous user mappings and a thread-safe C allocator with block reuse and page release. See [Dynamic user memory](USER_MEMORY.md).
- [x] Add process-private futex wait/wake and a blocking userspace mutex. See [Synchronization](SYNCHRONIZATION.md).
- [x] Preserve x87, MMX and SSE2 state per task across scheduling and syscalls. See [Floating-point state](FLOATING_POINT.md).
- [x] Initialize C thread-local storage for each task and restore its FS base across scheduling. See [Thread-local storage](TLS.md).

**Acceptance so far:** QEMU/SeaBIOS and QEMU/OVMF delivered `#UD` (`vector=6`), `#DE` (`vector=0`), general `#PF` (`vector=14`, expected CR2), a read-only 4 KiB write `#PF`, and `#DF` (`vector=8`) with `DOUBLE FAULT IST=ok`. Separate BIOS QEMU runs prove PIT preemption through CPU-bound parent/child ordering and COM1 IRQ4 delivery through received-byte counts in the shell test. Timer and UART stability and AMD physical hardware remain unverified; IRQs other than PIT IRQ0 and COM1 IRQ4 remain masked.

## Milestone 3 — Memory and isolation

- [x] Build an initial physical page allocator from UEFI conventional-memory descriptors and BIOS E820 records; reserve bootstrap/kernel allocations and test allocate/free/double-free behavior at startup.
- [x] Expose a guarded live allocator snapshot through syscall 68 and terminal `free`, validating page accounting, malformed destinations, and denial to child applications in the UEFI desktop QEMU session.
- [x] Zero every allocated physical page after the kernel-owned map is active; verify page reuse below and above 1 GiB.
- [x] Normalize both firmware descriptor formats into one versioned AETHER memory-region format and reject incomplete BIOS E820 enumeration; a QEMU test forces the stage-2 64-entry truncation path and verifies allocator shutdown.
- [x] Replace firmware page tables with kernel-owned 2 MiB identity maps through 4 GiB; enable supervisor write protection.
- [x] Split a large mapping into 4 KiB pages and implement supervisor map, unmap, and translation operations; test TLB invalidation, read-only write faults, empty-leaf reclamation, and coalescing back to a large page.
- [x] Extend the bitmap allocator and identity map through 4 GiB; verify physical allocation above 1 GiB and high virtual mappings in BIOS and UEFI QEMU with 2 GiB guests.
- [x] Create independent page-table roots that share the supervisor kernel map; map/unmap user pages and reclaim private tables on teardown.
- [x] Enter a minimal CPL3 test image, return from `int 0x80`, recover from an unmapped stack-guard `#PF`, then verify a user-mode read from a supervisor page raises `#PF` with the expected CR2 and protection bits.
- [x] Track bounded user virtual-memory regions per address space, enforce read-only/read-write mappings, reserve optional unmapped guard pages, and release regions with caller-owned frames preserved.
- [x] Enable NX from CPUID/EFER, protect static kernel sections, and implement guarded read-only/read-write kernel regions that are always NX.
- [x] Add an aligned kernel heap over guarded NX regions, with splitting, coalescing, bounded growth, zeroed allocation, and reclamation of empty secondary regions.
- [x] Define and validate AEX v1 flat executable images; load programs from mounted AFS into separate ring-3 code, data, and guarded-stack mappings.
- [x] Add a bounded kernel task creation/reaping API with a fixed eight-slot pool, then expose validated child creation through the ring-3 syscall ABI with explicit handle ownership.

**Acceptance so far:** the version 1 common region representation contains 95 regions under QEMU/OVMF and 7 under QEMU/SeaBIOS with 256 MiB guests. Both pass the 32-round, 16-page allocation/free self-test and reject invalid frees. Host tests cover high physical allocation at 1 GiB, reserved BIOS/UEFI ranges winning overlaps, and rejection of incomplete, partial, or overflowing maps. A separate QEMU image forces the BIOS 64-entry cap branch and confirms allocator shutdown. BIOS and UEFI 2 GiB guests each report free pages above 1 GiB; startup tests allocate and free a high physical page, clear it on reuse, map a high virtual page, and verify the 4 GiB map boundary. Both firmware paths split a large page, update the TLB, coalesce uniform entries, reclaim empty leaf tables, and pass read-only fault checks. Address-space tests create two roots sharing supervisor kernel mappings and verify separate data. The CPL3 self-test queries syscall ABI v1, checks invalid and oversized writes plus an unknown call, writes a message through the bounded console syscall, executes from a user executable page, stores to a user NX page, and returns through `int 0x80`, recovers from a read fault on its unmapped stack guard, proves an instruction-fetch fault on NX data, then proves a supervisor-page read faults with user protection bits and CR2 at 1 MiB. BIOS and UEFI runs, including 2 GiB guests, verify these transitions. NX is a CPU prerequisite. Kernel text is read-only/executable, rodata read-only/NX, and data+BSS read/write/NX. The kernel heap grows over guarded regions, aligns allocations to 16 bytes, coalesces freed adjacent blocks, reclaims empty secondary regions, and tests allocation errors and zeroing. A shared 64 MiB high kernel arena supports up to 16 owned read-only or read/write regions with one-page guards and NX; read-only mappings also protect their identity aliases. Physical memory above 4 GiB is unmanaged. The bounded kernel task API loads AEX programs from AFS; `make afs-mount-test` executes a ring-3 image through exit and rejects a checksum-damaged executable.

## Milestone 4 — Kernel services and process model

- [x] Define and verify initial syscall ABI v1 with version query, bounded console output, and checked error returns for the built-in CPL3 address space.
- [x] Provide bounded eight-message IPC queues, sender identity, scoped peer checks, and blocking sends with wakeup on space, revocation, or receiver exit.
- [x] Add cooperative yield/exit switching between two isolated built-in user tasks.
- [x] Add timer-driven round-robin preemption among runnable AEX tasks.
- [x] Add validated AEX v1 loading plus bounded kernel task creation and exit-time resource reaping.
- [x] Add a task-creation syscall with copied filename validation, non-reused handles, four-child per-parent quota, AEX memory bounds, and exit cleanup.
- [x] Add blocking wait for a selected immediate child; wake the parent on that child's exit and return its exit value.
- [x] Add immediate-child status queries, including zombie exit values, and block only the caller during console input waits.
- [x] Add a bounded task-child snapshot API for parent-owned handles, states and exit values; cover sizing, invalid user buffers, zombie visibility and reap removal in BIOS/UEFI QEMU.
- [x] Verify the capability-gated system-wide AEX snapshot and terminal `ps` in BIOS and UEFI QEMU, including a child process being denied access without `SYSTEM_TASKS`.
- [x] Add blocking IPC receive with caller-only sleep and wakeup from an authorized sender.
- [x] Add send-only IPC capabilities between direct siblings and receive-side sender-handle reporting for AEX services.
- [x] Give AFS read, write, and execute rights to tasks explicitly and allow only subset delegation.
- [x] Delegate AFS rights to exact root filenames and reject sibling-file access and escalation.
- Move drivers and services out of the kernel when the isolation model supports it.

**Acceptance evidence:** BIOS and UEFI QEMU task tests switch between separate roots, reject invalid IPC handles/ranges/sizes, exchange messages, exit, and verify resource cleanup. The BIOS AFS test launches packaged AEX images, checks initialized data and BSS, then creates a child from ring 3, checks invalid pointers, oversized/missing/corrupt names and simultaneous sibling creation plus selected-child wait/reap, exchanges messages between parent and child, waits for both tasks to exit, and verifies cleanup. It also proves that the root AFS task can delegate global rights and exact filename capabilities: the child reads `payload.bin`, writes `childout`, launches and waits for the specifically delegated `smoke.aex`, is denied sibling-file access and directory listing, and cannot escalate a WRITE capability. Invalid masks are rejected, and the host validates the child-created file. `make user-session-test` launches child AEX images and verifies shell commands over UART and QMP keyboard input, default-deny child access, services, and no-init fallback. `make preemption-test` verifies PIT scheduling of CPU-bound parent and child tasks. `make blocking-input-test` requires the parent to block on input, lets its child print and exit, observes the kernel idle loop, injects UART input, and checks `TASK_STATUS` plus `TASK_WAIT` before clean session exit. `make blocking-ipc-test` requires an AEX task to block on an empty mailbox and verifies its wake and message receipt after an authorized child sends. `make ipc-service-test` verifies that an AEX manager grants only sibling IPC directions, gives a server handle to a client, and completes a blocking request/reply with sender identity. Handles are unique during a boot and dead slots are reusable.

## Milestone 5 — Device path for development hardware

- [x] Read PCI configuration mechanism #1 and report a bounded inventory without modifying device configuration. BIOS and UEFI smoke tests require at least one enumerated function.
- [x] Implement a minimal documented legacy VirtIO PCI block path for synchronous 512-byte sector reads/writes and negotiated flush; validate with a disposable QEMU disk and host-side persistence check.
- [x] Add a bounded Ethernet II and IPv4 packet parser and verify it in host tests and BIOS/UEFI QEMU boot self-tests.
- [x] Add modern VirtIO PCI capabilities for block and network, including high MMIO BAR mapping. Verify legacy, transitional and modern paths in BIOS and UEFI. See [VirtIO PCI transport](VIRTIO_PCI.md).
- [x] Reset failed VirtIO block and network queues before reclaiming DMA memory, quarantine devices that fail to reset, and verify reinitialization in BIOS and UEFI.
- [x] Transfer AFS blocks in single VirtIO requests and collect read-ahead through MSI-X, with polling on legacy devices.
- [x] Deliver modern VirtIO-net RX notifications through MSI-X and wake blocked tasks, with timed polling when MSI-X is unavailable. Verify BIOS and UEFI with one and four CPUs.
- [x] Add an NVMe PCIe storage path with controller identification, bounded queues, AFS reads, writes and flushes. Verify 512-byte and 4 KiB namespaces in BIOS and UEFI QEMU. See [NVMe storage](NVME.md).
- [x] Deliver NVMe I/O completion through MSI-X and wake a blocked storage task; verify timer polling when MSI-X setup is unavailable in BIOS and UEFI QEMU. See [NVMe storage](NVME.md).
- [x] Expose an AFS capacity snapshot through syscall 64, terminal `df`, and a Settings storage panel; use a dedicated global task right and verify block accounting, delegation, denial, refresh and pointer validation in host and QEMU tests.
- [x] Add a reproducible host-KVM test that boots BIOS and UEFI images with the physical AMD host CPU profile, exercises QEMU's AMD TopologyExtensions leaf, and verifies four-CPU startup. See [Hardware testing](HARDWARE_TESTING.md); this does not replace bare-metal testing.
- [x] Enable the xHCI primary event interrupter through MSI-X after BSP APIC setup, drain event TRBs into a bounded software queue in the top half, and keep timer-driven HID/hotplug state processing plus polling fallback. QEMU keyboard and mouse tests require a delivered MSI-X event.
- Extend queue and feature support across additional device protocols and hardware.
- [x] Expand contiguous VirtIO block DMA transfers to 32 sectors; verify zero-length and over-limit rejection, 32-sector read/write/read-back and host-visible persistence for legacy and modern interfaces, with BIOS/UEFI reset-recovery coverage across legacy, transitional and modern devices.
- [x] Inventory an actual AMD development host and document its available NVMe, USB, networking, audio, and graphics devices before selecting driver targets. See [Hardware testing](HARDWARE_TESTING.md); native device support remains open.
- [x] Discover HDA function groups and widgets, parse bounded connection lists, find an output path, program route selectors, negotiate/read back 48 kHz 16-bit stereo PCM, enable/read back the output pin, verify test-only cyclic output-stream DMA, and capture nonzero PCM through QEMU under BIOS and UEFI. Audible playback, HDA interrupts and physical AMD audio remain open. See [HDA](HDA.md).
- [x] Discover PCI xHCI controllers and validate capability-register offsets and BAR bounds without starting the controller; verify the QEMU controller through BIOS and UEFI, including a UEFI BAR above 4 GiB.
- [x] Read xHCI root-port status without mutating controller state; verify attached USB keyboard/mouse ports through BIOS and UEFI QEMU and cover malformed BAR/port bounds in host tests.
- [x] Prepare bounded DMA structures, request OS ownership when USB Legacy Support is advertised, halt and reset the controller, install a 256-entry command ring and polling event ring, then start the controller. Exercise `Enable Slot` and `Disable Slot` through command completions. Verify initialization and attached root ports under BIOS and UEFI QEMU. See [xHCI controller foundation](XHCI.md).
- [x] Reset one connected xHCI root port, issue `Address Device`, establish Endpoint 0's transfer ring, fetch Device and Configuration Descriptors, and identify a boot HID interrupt-IN endpoint. Verify BIOS and UEFI QEMU with attached keyboard and mouse.
- [x] Verify xHCI boot-keyboard interrupt-IN completions and foreground input delivery in BIOS and UEFI QEMU with i8042 disabled, including high-speed and full-speed input. See `xhci-hid-qemu-test` and the full-speed targets in [xHCI status](XHCI.md).
- [x] Route three-byte USB boot-mouse reports into the foreground input queue; verify relative motion and left-button state in BIOS QEMU with i8042 disabled.
- [x] Track and enumerate multiple connected xHCI slots at boot; verify separate keyboard and mouse reports simultaneously in BIOS QEMU with i8042 disabled.
- [x] Detect root-port disconnects during polling, stop re-arming that slot's HID transfer, and verify QMP removal while retaining controller-owned DMA pages.
- [x] Submit Disable Slot without blocking the timer, consume its completion, and reclaim the disconnected slot's DMA pages; verify QMP removal in BIOS QEMU.
- [x] Reset a newly connected root port and complete `Enable Slot` through timer-driven states; verify the new slot after QMP device addition.
- [x] Add asynchronous Address Device and USB control-transfer states to configure and deliver input from a hotplugged HID device; verified with a QMP-added mouse in BIOS QEMU.
- [x] Repeat asynchronous xHCI hotplug enumeration at full speed through BIOS and UEFI, then verify the replacement mouse report reaches the foreground input queue.
- [ ] Verify low-/SuperSpeed HID at runtime, then validate USB paths on physical AMD hardware. The host unit suite exhaustively covers descriptor interval values; runtime HID interval coverage remains limited to QEMU-provided devices.
- Use UEFI GOP first for display; native AMD GPU acceleration remains a separate long-term driver effort.

**Acceptance so far:** PCI IDs are inventoried. `make xhci-qemu-test` verifies controller reset/start, DMA ring setup, slot command completions, USB2 root-port reset, `Address Device`, Device and Configuration Descriptor transfers, `Configure Endpoint`, `SET_CONFIGURATION`, and HID boot protocol setup under BIOS and UEFI. The descriptor parser has host tests for bounds, malformed records, endpoint direction and transfer type. `make xhci-hid-qemu-test` verifies keyboard keydown and keyup reports; `make xhci-mouse-qemu-test` verifies relative motion and left-button state while the desktop compositor is ready. Both pass in BIOS QEMU with i8042 disabled. `make xhci-full-speed-keyboard-qemu-test` and its UEFI variant verify a full-speed boot keyboard's `bInterval=10` and keydown/keyup delivery. `make xhci-full-speed-mouse-qemu-test` and its UEFI variant verify a full-speed mouse's `bInterval=10`, translated to xHCI's rounded interval field, and deliver relative motion/button input. Host unit tests exhaustively check full-speed intervals 1 through 255 ms, USB-valid low-speed intervals 10 through 255 ms, and high-/SuperSpeed values 1 through 16; they reject low-speed intervals below 10 ms. Runtime input remains at the intervals QEMU devices provide. The BIOS and UEFI variants of `xhci-multi-qemu-test` enumerate separate keyboard and mouse slots, verify both input paths, remove the mouse, observe asynchronous `Disable Slot` completion and DMA reclamation, then verify keyboard input continues. Each adds a replacement mouse through QMP and observes timer-driven root-port reset, `Enable Slot`, `Address Device`, asynchronous Device and Configuration Descriptor transfers, `Configure Endpoint`, `SET_CONFIGURATION`, HID boot protocol setup, and the injected mouse report delivered after hotplug. Both variants pass with i8042 disabled. Low-/SuperSpeed runtime coverage and physical AMD USB hardware remain open. The code requests the OS-owned semaphore when the controller advertises USB Legacy Support; QEMU does not independently prove firmware ownership contention. QEMU's transitional legacy VirtIO block device (PCI 1af4:1001) passes sector read, write, read-back, negotiated flush, and host-side persistence checks. The driver uses one queue with foreground waits and optional interrupt-driven read-ahead. Ethernet, IPv4, and initial IPv6 parsing and a VirtIO-net device are covered in Milestone 8. Physical devices remain open.

## Milestone 6 — Storage and system services

- [x] Cache the bounded root directory and inode table after mount. Publish cache changes only after journal completion and rebuild after recovery.
- [x] Support hierarchical AFS paths, journaled directory creation, file writes, file moves and deletion of empty directories. Verify BIOS and UEFI recovery and expose navigation in Files.
- [x] Batch contiguous file reads into up to four AFS blocks per VirtIO request while retaining single-block read-ahead; verify maximum-size and unaligned reads with counted host I/O and the 9,000-byte file in BIOS QEMU.
- [x] Suspend individual tasks during AFS data and journal writes and flushes. Preserve ordered publication and complete a prepared transaction after its caller exits.
- [x] Specify AFS v1 on-disk layout before kernel writes; document that it is an initial, not yet frozen format.
- [x] Implement host-side image formatting, inspection, and corruption tests before kernel writes are enabled.
- [x] Mount and validate root metadata read-only from a VirtIO disk; verify malformed-image rejection in QEMU.
- [x] Add root-directory file lookup and bounded byte-range reads; validate cross-block reads and EOF from a QEMU VirtIO image.
- [x] Add journaled kernel file writes, allocation updates, copy-on-write replacement, and prepared-record recovery checks.
- [x] Suspend individual ring-3 readers during VirtIO data requests, with MSI-X wakeups, timer fallback, cancellation and filesystem-generation validation.
- [x] Expose bounded root-file reads and journaled create/replace writes to ring-3 programs, with mapped-buffer validation and QEMU persistence checks.
- [x] Attempt AFS mount and `init.aex` launch during normal startup when a supported VirtIO disk is attached; continue to the kernel console if the device, volume, or init program is unavailable.
- [x] Add optional root-level `services.cfg` startup entries, start each AEX with no AFS rights except the compositor’s scoped configuration read, and test bounded parsing and invalid-entry continuation in BIOS QEMU.
- [x] Add an optional service supervisor with bounded restart policies, AEX arguments, per-service status, and a persistent lifecycle log. Verify restart limits and reboot persistence in QEMU.
- [x] Add named service discovery with an explicit connection ACL, bidirectional IPC grants, revocation on disconnect or restart, and QEMU reconnection checks.
- [x] Revoke AFS and network rights from a live child and descendants, including global, filename-scoped, and path-scoped grants. Verify BIOS and UEFI process-tree isolation.

**Acceptance so far:** `make afs-test` formats and inspects disposable images; tests reject truncated and checksum-corrupted metadata and exercise files in non-overlapping extents. `make afs-mount-test` verifies BIOS QEMU reads, AEX execution, ring-3 file creation and read-back, per-task global and filename-scoped rights, kernel create/replace writes across boots, host-side data and metadata validation, malformed-image rejection, and recovery from a prepared redo record. `make user-session-test` verifies the default kernel launches `init.aex` from an attached AFS volume and safely falls back when the file is absent. Writes require device `FLUSH`; physical storage and real power interruption remain untested. `make afs-revocation-qemu-test` verifies live removal of global, filename, path, and network rights throughout a three-level process tree under BIOS and UEFI, plus `-EPERM` and `-EACCES` failures without partial revocation.

On 2026-12-27, `make system-disk-qemu-test bios-system-disk-qemu-test`
passed with the generated GPT image. The desktop booted from its own AFS
partition on UEFI and BIOS via VirtIO-blk and NVMe. Tests verified writes
across remounts, isolation from unrelated disks, duplicate ESP identity
rejection, and rejection of damaged GPT/kernel data. The desktop interaction
suite also passed from the GPT system disk on both firmware paths. The
standalone image verifier accepted the output and wrote partition and
whole-image SHA-256 values to a manifest under `build/`.

The initial ring-3 shell supports `help`, `version`, root `ls`, `cat <file>`, synchronous `run <aex> [args...]`, concurrent `start <aex> [args...]`, `start-read <aex> [args...]`, `start-net <aex> [args...]`, per-child `status`, nonblocking `reap`, selected `wait N`, `stop N`, wait-all, and `exit`. Each AEX launch command accepts single or double quotes and backslash escapes, with up to eight 63-byte arguments; `start-read` and `start-net` preserve their read-only AFS and network rights respectively. The same lexer handles quoted paths for `ls`, `cat`, `mkdir`, `rename`, `rm`, and `edit`, bounded to 96 bytes per shell path token, with AFS components capped at 56 bytes. It accepts COM1 or an optional translated PS/2 keyboard. The QEMU user-session test sends `version` and `exit` through QMP keyboard events, verifies 13 translated make codes arrived through IRQ1 and that UART received no test bytes. IRQ1 uses the same blocked-reader wake path as COM1 IRQ4. PS/2 supports set-1 US ASCII with Shift, Caps Lock, Enter, Backspace, and Tab; extended keys and alternate layouts remain unsupported. On UEFI, AEX console output is also drawn into the validated GOP framebuffer using a fixed-width text grid with line wrapping, tabs, backspace, and scroll; BIOS keeps COM1 as the interactive text path.

## Milestone 7 — User interaction

- [x] Extend the initial shell's general command parser beyond AEX run arguments; reuse the bounded lexer for AFS paths, supervisor names, and child indexes. `make user-session-test` and `make services-qemu-test` verify quoted operands and malformed input.
- [x] Parse quoted and backslash-escaped arguments for synchronous and concurrent AEX launches; reject malformed quotes, trailing escapes, more than eight arguments, and arguments over 63 bytes.
- [x] Reuse the bounded lexer for quoted AFS paths in `ls`, `cat`, `mkdir`, `rename`, `rm`, and `edit`; preserve both rename operand lengths.
- [x] Reuse the bounded lexer for supervisor `svc start`, `svc stop`, and `svc restart` names; reject extra operands and malformed quoting.
- [x] Parse selected-child `wait N` and `stop N` operands through the bounded lexer; accept quoted or escaped single-digit indexes and reject extra or empty operands.
- [x] Add an initial UEFI GOP boot console with bounded RGBX/BGRX mode validation and VGA fallback for BIOS.
- [x] Add optional PS/2 keyboard input to the ring-3 console, with IRQ1 buffering and blocked-reader wakeup.
- [x] Render the ring-3 console through UEFI GOP with line editing, wrapping, vertical scrolling, a caret, and basic ANSI SGR color attributes.
- [x] Add a bounded ordered-layer compositor core with alpha blending and clipping.
- [x] Expose one bounded, kernel-owned graphics surface per AEX task; validate copied updates, UEFI composition, ownership, and task-exit cleanup.
- [x] Route translated PS/2 keyboard input to the foreground GOP surface owner and prevent the shell from consuming those bytes.
- [x] Enable the optional PS/2 auxiliary device and route relative movement/button events to the foreground surface owner.
- [x] Add an isolated ring-3 compositor service and bounded window protocol over granted sibling IPC; integrate the named `compositor` service with `services.cfg` and shell `start`, passing only its task handle and bidirectional IPC grants to the client.
- [x] Route translated keys to the first/focused window and hit-tested PS/2 mouse events to the window under the pointer; raise/focus on left press and verify QMP events reach the client.
- [x] Negotiate IntelliMouse PS/2 wheel packets and expose signed wheel motion through the mouse syscall and window IPC event without changing structure sizes; verify injected wheel-up reaches ring 3 through both the foreground surface syscall and UEFI window service.
- [x] Verify visible browser-page scrolling under UEFI QEMU for both HTTP and HTTPS: wheel-down reveals a lower-page marker and wheel-up restores the start; navigation, window resize/maximize/restore, and shutdown remain verified in the same runs.
- [x] Verify visible terminal-history scrolling under UEFI QEMU: PageUp and PageDown each change the framebuffer history region after retained output is generated; physical mouse behavior remains untested.
- [x] Detect client exit through revoked IPC grants, reclaim its windows, and verify damage restoration and slot reuse.
- [x] Notify old and new focused windows over IPC and verify focus loss/gain while raising an overlapping client window.
- [x] Draw a pointer cursor above service windows and verify its pixels, movement, and old-position repaint under UEFI QEMU.
- [x] Increase bounded client windows to 120x120 and verify drawing at the maximum-size corner in UEFI QEMU.
- [x] Render focused/unfocused title bars and drag a window by holding its title bar; verify focus colors and moved content in UEFI QEMU.
- [x] Track old/new window and cursor rectangles independently, compose ordered layers once per damage batch, and verify restoration across overlapping windows in UEFI QEMU.
- [x] Benchmark large-window redraw cost using the shared move/drag damage path. Compare merge thresholds in QEMU and retain the default pending physical measurements. See [Desktop redraw benchmark](DESKTOP.md#compositor-redraw-benchmark).
- [x] Document the synchronous window and basic text helpers and build a keyboard-driven AFS file manager.
- [x] Build a bounded AFS text editor on the window client API with per-file capabilities and QEMU keyboard/save coverage.
- [x] Build desktop settings for persistent themes and reduced motion, with a windowed client and QEMU restart verification.
- [x] Render original desktop icons with hover-only animation and a reduced-motion option.
- [x] Fill the firmware framebuffer with the indexed iceberg wallpaper and add a taskbar, launcher, window titles and UTC clock. Verify the desktop through BIOS/VBE and UEFI/GOP in QEMU.
- [x] Launch Files, Settings, and Editor from desktop icons through init with scoped application permissions.
- [x] Minimize windows from their title bars or taskbar buttons and restore them through the taskbar, with focus and input routed to visible windows.
- [x] Send cooperative close requests from title bars and preserve unsaved editor changes until the user confirms.
- [x] Maximize and restore windows to the desktop work area, with responsive client redraws and resize acknowledgements.
- [x] Back the initial shell's `status` display with the kernel's bounded direct-child snapshot, including exited children until they are reaped; verify existing state labels through the user-session QEMU test.

**Acceptance so far:** `make test` verifies ordered ARGB surface composition, alpha blending, edge clipping, stride padding, and invalid-layer rejection. `make runtime-console-test` under OVMF/QEMU with `EPYC-v4` verifies QMP mouse movement, left click, and wheel-up delivery to the ring-3 foreground surface owner. `make mouse-hid-test` covers PS/2 three- and four-byte packets, signed wheel conversion, side buttons, HID input, owner filtering, and bounded queue behavior. `make user-session-test` verifies shell process status from the kernel's direct-child snapshot, including state labels and exited-child/reap behavior, and verifies that the initial shell passes quoted, escaped, and empty AEX arguments through `TASK_CREATE_WITH_ARGS` for `run`, `start`, `start-read`, and `start-net`, and rejects unterminated quotes, a trailing escape, more than eight arguments, an overlength argument, and an empty executable name. `make uefi-compositor-service-test` boots the ordinary `init.aex`, starts `compositor` through `services.cfg`, launches overlapping clients with the shell `start` command, verifies IPC bootstrap, cursor and window edge pixels, cursor movement and old-position restoration, focused/unfocused title-bar pixels, QMP dragging with preserved content and exposed old position, wheel-up delivery into the AEX window event by checking a client-rendered marker pixel, bottom-right grip resizing with preserved overlap, cleared pixels after shrink/regrow, invalid IPC resize rejection without mutation, valid IPC resize and redraw, focus loss/gain delivery, mouse/key routing, and five abrupt client exits with screenshot-checked repaint plus a fifth launch proving capacity is reclaimed. It also checks that `start` has no AFS rights, `start-read` grants listing/read access but denies writes, and the file manager renders, navigates and reads an AFS file. Repainting sends old/new window and cursor rectangles separately, orders active layers once per damage batch, and presents once. The service uses one kernel-buffered surface and blends windows in user space. Physical-display evidence remains open. BIOS has no GOP support, the console caret is static, and color support is limited to basic SGR foreground/background and reset.

## Milestone 8 — Networking and secure updates

- [x] Add bounded Ethernet II framing and IPv4 parsing with variable header lengths, total-length checks, header checksums, and fragmentation metadata; cover malformed packets in host tests and BIOS/UEFI QEMU boot self-tests.
- [x] Add an independently tested IPv4 UDP frame codec with IPv4 and UDP checksum handling, strict lengths, and fragment rejection; integrate the codec with the network service.
- [x] Add a bounded Ethernet/IPv4 ARP codec for requests, replies and zero-sender address probes; integrate address probing, announcement and conflict defense with DHCPv4.
- [x] Add a bounded DHCPv4 client state machine for Discover/Offer/Request/Ack, lease renewal, rebinding and expiry with strict BOOTP/options validation; send and receive DHCPv4 through the Ring 3 network service.
- [x] Add bounded IPv4 address conflict detection: three zero-source ARP probes, a quiet interval, announcement, conflict recognition during probing and active use, DHCPDECLINE and delayed reacquisition.
- [x] Add host-tested IPv4 local/on-link/default-gateway route selection from the DHCP lease and wire it into the IPv4 neighbor cache and user UDP endpoint.
- [x] Add an eight-entry IPv4 neighbor cache with validated ARP learning, aging, bounded retries and failure state; retry pending user UDP sends while ARP resolution is active.
- [x] Add Ring 3 IPv4 UDP bind/close/receive and bounded send IPC, with local delivery, DHCP route selection, ARP lookup and bounded automatic retries while neighbor resolution is pending.
- [x] Extend queued IPv4 UDP sockets to 1232-byte datagrams with staged IPC sends and chunked receive reads; verify a maximum-size round trip under BIOS and UEFI QEMU and host-side queue/offset bounds.
- [x] Verify DHCPv4 DORA, T1 renewal, ARP address probing and announcement, on-link ARP resolution, and bidirectional IPv4 UDP endpoint delivery under BIOS and UEFI QEMU with the EPYC-v4 profile.
- [x] Verify DHCPv4 T2 rebinding under BIOS and UEFI QEMU: leave the T1 Renew unanswered, check broadcast Rebind without Server Identifier, and accept an ACK from a second server.
- [x] Verify an actual ARP claim during address probing, DHCPDECLINE, a fresh Discover after the cooldown, and reacquisition with a different address under BIOS and UEFI QEMU.
- [x] Add a transitional VirtIO-net legacy PCI driver with bounded 256-entry RX/TX queues, completion handling, and checked frame ownership; verify both directions through QEMU's framed socket backend.
- [x] Expose bounded raw frame send, receive, and MAC lookup to Ring 3 through a delegable network right. Verify access denial, argument validation, and a client exchange on BIOS and UEFI.
- [x] Add a bounded IPv6 packet parser for the base header and structural extension headers, with malformed-packet tests and QEMU receive coverage.
- [x] Reassemble bounded IPv6 fragment sets out of order, reject overlap and invalid ECN combinations, expire incomplete sets, and verify UDP delivery under BIOS and UEFI QEMU.
- [x] Replace MAC-derived SLAAC interface identifiers with RFC 7217 stable opaque identifiers using a protected persistent per-install secret, prefix-specific generation and bounded DAD-counter retries. Host tests cover derivation and retries; BIOS/UEFI QEMU tests cover Neighbor discovery, conflict retry, resolution, DHCPv6, and normal desktop first-boot secret provisioning/readback.
- [x] Add a Ring 3 ICMPv6 service for link-local echo replies and responses to Neighbor Solicitations. Verify checksums and replies through QEMU on BIOS and UEFI.
- [x] Resolve link-local neighbors through IPC, with a bounded cache, expiration, solicitation retries and timeout. Verify the exchange on BIOS and UEFI.
- [x] Track neighbor reachability through REACHABLE, STALE, DELAY and PROBE, including unicast probes, expiry after failed probes, and trusted upper-layer confirmation. Apply Router Advertisement Reachable Time randomization and Retrans Timer values, and seed or refresh the router's STALE link-layer binding from SLLAO. Verify neighbor resolution, DNS, TCP, HTTP, and browser HTTP/HTTPS on BIOS and UEFI QEMU.
- [x] Configure autonomous /64 addresses with DAD, lifetime transitions and the unauthenticated two-hour rule. Verify global ICMPv6 and duplicate rejection in QEMU.
- [x] Transfer IPv6 UDP payloads up to 1232 bytes through bounded IPC chunks and verify bidirectional delivery in BIOS and UEFI QEMU.
- [x] Provide bounded IPv6 UDP endpoints over IPC with checksum validation, route selection and neighbor resolution. Verify bidirectional datagrams in QEMU.
- [x] Select IPv6 next hops and source addresses through IPC, and resolve global neighbors covered by an on-link prefix. Verify direct and routed destinations in QEMU.
- [x] Solicit routers and retain validated default-router and prefix advertisements with lifetimes and an IPC query interface. Check discovery on BIOS and UEFI.
- [x] Retain the validated Router Advertisement Managed and Other Configuration flags for DHCPv6 policy; verify flag updates and clearing with host tests and the BIOS/UEFI neighbor-discovery QEMU suite.
- [x] Probe the derived link-local address with Duplicate Address Detection before enabling the service. Verify conflict rejection and successful startup on BIOS and UEFI.
- [x] Add a bounded DNS AAAA resolver over IPv6 UDP, validate compressed names and CNAME chains, and test replies and timeout in QEMU.
- [x] Discover recursive DNS servers through IPv6 RDNSS advertisements and try alternate servers on timeout.
- [x] Discover DNSSL search suffixes and resolve single-label names through the advertised search list.
- [x] Add system-selected DNS IDs and source ports using the hardware random syscall.
- [x] Add an optional bounded positive DNS cache with TTL expiry and per-server keys.
- [x] Retry truncated DNS replies over TCP with length framing and bounded message storage.
- [x] Add EDNS(0) with a 1232-byte UDP payload limit, strict OPT validation and TCP fallback that omits OPT; verify queries and fallback with an independent DNS peer in BIOS and UEFI QEMU.
- [x] Add an explicit DNS AAAA resolver over IPv4 UDP and verify the query and answer through the IPv4 endpoint service in BIOS and UEFI QEMU.
- [x] Feed DHCPv4 option 6 DNS servers into the network control service and use them as the system AAAA resolver fallback after RDNSS; verify automatic selection through the QEMU DHCPv4 peer on BIOS and UEFI.
- [x] Let the IPv6 service sleep for up to 100 ms between protocol work while MSI-X RX wakes it immediately; retain one-tick fallback on legacy or non-MSI-X devices.
- [x] Derive TCP's local MSS from the validated IPv6 interface MTU, reserve room for negotiated TCP options, and re-segment retransmissions after MTU changes; verify 1280- and 1500-byte configurations on the host and through BIOS/UEFI QEMU peers.
- [x] Validate ICMPv6 Packet Too Big quotes against active TCP tuples and outstanding sequence ranges, cache per-destination PMTU for a bounded lifetime, and promptly re-segment outstanding data; verify parser and stream behavior on the host and inject a captured-quote PTB during an active transfer under BIOS and UEFI QEMU.
- [x] Implement bounded TCP over IPv6 with active and passive handshakes, retransmission, flow control and close. Verify both firmware paths against an independent peer.
- [x] Generate TCP initial sequence numbers in the service using a hardware-generated key.
- [x] Retain released TIME-WAIT connections in a separate bounded table.
- [x] Buffer out-of-order TCP data and FINs within the receive window.
- [x] Add a bounded multi-segment TCP sender with slow start, congestion avoidance, fast retransmit and recovery.
- [x] Negotiate TCP SACK and track selectively acknowledged ranges during loss recovery.
- [x] Apply the RFC 6675 loss threshold for bytes or three discontiguous SACK ranges and begin fast recovery when SACK evidence identifies the first hole; verify the two-range and three-range boundaries on the host and the independent BIOS/UEFI QEMU TCP peer.
- [x] Implement RFC 6675 `SetPipe` and `NextSeg` selection: lost ranges first, available new data second, fallback retransmission third, and one bounded rescue retransmission when necessary. Use the pipe estimate to gate recovery sends; verify multi-hole, fallback, rescue and pipe boundaries on the host and retain BIOS/UEFI QEMU recovery coverage.
- [x] Implement RFC 3042 Limited Transmit for the first two duplicate ACKs, constrained by the peer window and `cwnd + 2 MSS`; require fresh SACK information when SACK is negotiated and exclude Limited Transmit bytes from fast-recovery `ssthresh`. Verify SACK and non-SACK sends, two ACKs queued before polling, and partial-ACK/loss-threshold accounting on the host; verify both Limited Transmit sends and recovery from the third duplicate ACK with an independent BIOS/UEFI QEMU peer.
- [x] When an RTO interrupts SACK recovery, preserve its `RecoveryPoint` and suppress a new recovery phase until cumulative ACK reaches that point; verify timeout retransmission, fresh SACKs below the point, and release at the cumulative ACK in host tests and with the independent BIOS/UEFI QEMU peer.
- [x] Emit one RFC 2883 DSACK range for the first duplicate run in a received segment, including data below the cumulative ACK and duplicate out-of-order data; verify both cases and wraparound on the host, then verify both DSACK forms with the independent BIOS/UEFI QEMU TCP peer.
- [x] Negotiate TCP window scaling and apply the peer's shift to established windows.
- [x] Negotiate TCP timestamps, echo recent values, reject stale segments with PAWS and use timestamp RTT samples.
- [x] Negotiate classic TCP ECN, preserve IPv6 ECN codepoints, echo CE with ECE, reduce congestion on ECE and acknowledge it with CWR; verify CE/ECE/CWR against an independent QEMU peer on BIOS and UEFI.
- [x] Handle simultaneous TCP open without advancing or retransmitting the local SYN sequence incorrectly; verify it against an independent peer under BIOS and UEFI while retaining active HTTP/HTTPS and passive-listener coverage.
- [x] Provide an IPv6 HTTP/1.1 GET client with bounded response parsing and BIOS/UEFI integration tests. See [HTTP.md](HTTP.md).
- [x] Send sequence-correct stateless RST replies for unmatched non-RST TCP segments; verify ACK, payload, SYN, FIN and reset-loop suppression with an independent IPv6 peer under BIOS and UEFI QEMU.
- [x] Parse receive-side TCP urgent pointers and expose their bounded offset from unread stream data; verify out-of-order data and marker consumption in host and BIOS/UEFI QEMU tests.
- [x] Send TCP urgent data through the user service, preserve its pointer across MSS segmentation and retransmission, and clear it when acknowledged; verify with host tests and an independent BIOS/UEFI QEMU peer.
- [x] Deliver receive-side TCP urgent marker changes as bounded unsolicited IPC events and make TCP clients tolerate them between replies; verify event delivery in the independent BIOS/UEFI QEMU exchange.
- Extend TCP with more options and conformance testing.
- [x] Add bounded DHCPv6 Solicit, Request and Information-request builders plus strict Advertise/Reply parsing for DUID-LL, IA_NA/IAADDR, DNS and search options; cover valid and malformed messages with host tests.
- [x] Connect DHCPv6 Solicit/Advertise/Request/Reply and Information-request/Reply to validated RA M/O policy, retry active exchanges, run DAD before exposing IA_NA addresses, merge DHCP DNS/search options into router IPC, and verify stateful and O-only exchanges under BIOS/UEFI QEMU.
- [x] Schedule DHCPv6 Renew at T1 and Rebind at T2, accept a replacement server after Rebind, and withdraw an expired IA_NA plus its DHCP options. Verify timer transitions and expiry in host tests, and exercise Renew/Rebind over BIOS/UEFI QEMU.
- [x] Verify DHCPv6 IA_NA, DAD, DNS/search and T1 renewal against independent `dnsmasq` and Kea servers under BIOS and UEFI QEMU.
- Use established cryptographic specifications and conformance vectors for TLS; do not invent cryptographic algorithms.
- [x] Implement and test SHA-256, HKDF, X25519, ChaCha20-Poly1305 and the
  TLS 1.3 SHA-256 key schedule and encrypted record format. See
  [TLS protocol components](TLS_PROTOCOL.md).
- [x] Add a restricted native RSA/X.509 verifier, DNS identity checks and
  provisioned trust bundles. Test against an independent TLS server and in QEMU.
- [x] Read the boot RTC and expose UTC to applications. See [Clock](CLOCK.md).
- [x] Integrate the restricted authenticated TLS profile into the browser
  transport and verify a live HTTPS exchange in QEMU.
- Extend certificate algorithm and path support and review the cryptography
  independently before general-purpose use.
- [x] Define signed update metadata and verify packages in Ring 3 with a supplied rollback floor. Stage verified candidates in AFS and read them back. See [Signed update packages](UPDATES.md).
- [x] Implement signed UEFI loader and kernel verification, confirmed/trial slots, durable attempt accounting, automatic trial confirmation and recovery. Verify OVMF Secure Boot accepts the signed loader and rejects an unsigned replacement; see [Signed UEFI boot slots](BOOT_SLOTS.md).
- Implement a hardware-backed authenticated monotonic rollback floor before enabling unattended updates; the current EFI acknowledgement is not such a store.

**Acceptance so far:** `make net-packet-test`, `make ipv6-control-test`, BIOS/UEFI QEMU boot checks, `make virtio-net-test`, and `make dhcp6-qemu-test` cover malformed Ethernet/IPv4/IPv6 packets, extension and fragment metadata, kernel and Ring 3 TX, host-injected RX, IPv6 control replies, and a controlled DHCPv6 IA_NA, DNS/search, malformed Advertise/Reply rejection, T1 Renew and T2 Rebind exchange through a transitional VirtIO-net device. `make ipv6-reassembly-test` checks bounded out-of-order reassembly, overlap rejection, expiry, atomic fragments, pre-fragment extension headers and ECN combinations; `make udp-qemu-test` sends a fragmented UDP datagram out of order and verifies delivery in BIOS and UEFI. `make dhcp6-info-qemu-test` verifies an O-only Router Advertisement, Information-request without IA_NA, and DNS/search IPC configuration under BIOS and UEFI. Host DHCPv6 tests cover lease expiry and restart. The stable SLAAC IID helper and bounded retry pass host tests. The normal desktop image provisions a random persistent secret at first supervisor start, verifies AFS readback, and delegates only exact-file read access to the network service; the desktop QEMU test verifies the provision marker. `make neighbor-qemu-test` verifies prefix-specific stable SLAAC, DAD conflict retry and global/link-local Neighbor resolution, cache use and timeout in BIOS and UEFI. The raw network right is shared across a single receive queue. Modern and transitional RX can wake blocked tasks through MSI-X; legacy or non-MSI-X devices use the one-tick fallback. TX remains synchronous. Physical NICs, interoperability beyond tested fixtures and DHCPv6 servers, full DNS/TCP and TLS conformance, and update transport remain open. See [NETWORKING.md](NETWORKING.md) for protocol limits.

Recent network acceptance also includes `make tcp-qemu-test` and
`make tcp-pmtu-qemu-test`, which verify independent TCP transport and captured-
quote ICMPv6 PTB resegmentation under BIOS and UEFI.

**Full acceptance:** protocol suites and malformed-packet tests pass; TLS interoperability is verified against independent endpoints; update failures can recover to a known bootable state.

## Milestone 9 — Browser and broader compatibility

- [x] Add a native graphical HTML document browser with bounded CSS layout, local navigation, history and IPv6 HTTP fetching. See [AETHER Web](BROWSER.md).
- [x] Add bounded interactive HTML text, checkbox and submit controls with GET form encoding and HTTP/HTTPS integration tests.
- [x] Add mutually exclusive radio groups, required-group checks, arrow-key selection and successful-control GET encoding; verify end-to-end browser HTTP/HTTPS in UEFI QEMU.
- [x] Verify bounded browser redirects over HTTP and HTTPS in UEFI QEMU; host tests cover fragment inheritance, supported statuses and the five-hop limit.
- [x] Render ordered-list decimal markers separately from unordered-list bullets; verify host layout output and retain the browser QEMU regression path.
- [x] Honor bounded signed HTML ordered-list `start` and list-item `value` attributes; test invalid, negative and zero ordinals.
- [x] Support reversed HTML ordered lists, deriving the initial ordinal from list length unless `start` is supplied; preserve per-item overrides.
- [x] Render ordered-list decimal, alphabetic and Roman marker styles from the HTML `type` attribute, with bounded decimal fallback.
- [x] Add single-selection HTML lists with enabled-option keyboard navigation and selected-value GET encoding; verify the browser flow against an independent HTTP peer.
- [x] Add multiple-selection HTML lists with independent Space toggles, disabled-option skipping, required-value validation and repeated GET parameters; verify the browser flow against HTTP and HTTPS peers in UEFI QEMU.
- [x] Add bounded multiline HTML text areas with initial text, cursor movement, insertion/deletion and CRLF-normalized GET encoding; verify typed multiline values reach independent HTTP and HTTPS peers in UEFI QEMU.
- [x] Associate explicit and implicit HTML labels with supported controls; verify layout hit targets and control mapping in host tests.
- Add HTML/CSS/JavaScript compatibility in standards-based increments and use browser conformance suites.
- Expand hardware support based on named devices and reproducible test machines.

A modern browser engine and broad desktop hardware support are multi-year work. They are not prerequisites for a useful early AETHER developer system.

## 2026-12-21 — Window minimization

The title-bar dash and the focused taskbar button minimize a window.
Click its taskbar button to restore it. The compositor retains the
window's pixels and excludes it from hit testing and composition while
minimized. Focus moves to the topmost visible window. BIOS/VBE and
UEFI/GOP QEMU tests check the taskbar state and restored title bars.
The close control sends an IPC event to the window owner. Files, Settings,
Editor and Browser handle it through their normal close paths. The editor
prompts before discarding unsaved changes. QEMU tests exercise both the
close control and the editor confirmation.

## 2026-12-21 — Maximized windows

The compositor can maximize a window to the work area and restore its
previous geometry. It retains the original pixel allocation and uses a
separate bounded mapping while maximized. Resize events let Files,
Settings, Editor and AETHER Web redraw at the new dimensions. The client
helper acknowledges resize events, and the compositor clips old
maximized drawing requests until restoration is acknowledged.

BIOS and UEFI QEMU desktop tests exercise maximize and restore for
Files, Editor and Settings. The browser test exercises document reflow
and restoration after an ordinary resize.

## 2026-12-21 — Signed update verification and staging

The native AEX verifier checks RSA-PSS signatures, architecture, target,
sequence and streaming payload digests. The explicit staging command
writes only a verified package to AFS candidate files and checks
readback. QEMU tests cover BIOS and UEFI verification, invalid packages,
capability denial, staging limits and preservation of the previous
candidate on rejection. Boot activation and durable rollback protection
remain open. See [Signed update packages](UPDATES.md).


## 2026-12-21 — Web desktop entry

The desktop and launcher now open AETHER Web with a fourth original
hover-animated icon. F4 opens the browser through the same fixed shell
launch path. QEMU desktop checks exercise the icon, launcher entry and
shortcut alongside taskbar and window controls.


## 2026-12-21 — Signed UEFI boot slots

An optional UEFI loader verifies signed kernels in two slots. It persists
trial attempts before handoff and returns to the confirmed slot on failure
or exhaustion. Host tooling stages and manually confirms a trial. OVMF
tests cover read-only media, corrupt packages, damaged records and fallback.

Signed BIOS loading and protected rollback state remain open. Physical
firmware authentication remains unverified.
See [Signed UEFI boot slots](BOOT_SLOTS.md).

## 2026-12-28 — Automatic signed-trial health acknowledgement

The UEFI trial kernel now writes a persistent health record through
`SetVariable` after boot initialization and self-tests complete. The next
loader validates the record against the trial generation, slot and sequence,
then durably confirms the slot before removing the variable. OVMF/QEMU testing
covered the trial boot, Runtime Services mapping, variable persistence across
restart, and automatic promotion to the confirmed slot. Runtime Services must
fit the current 0–512 GiB identity map; unavailable or failed variable writes
leave the trial subject to its regular attempt limit and fallback. The record
and disk state do not provide authenticated anti-rollback against a malicious
kernel or firmware.

## 2026-12-28 — UEFI Secure Boot loader enforcement

The OVMF/QEMU test now verifies firmware enforcement at the EFI application
boundary. It adds an ephemeral certificate to a disposable Secure Boot `db`,
signs a copy of the AETHER EFI loader, and boots both signed and unsigned
copies. OVMF accepted the signed loader through to AETHER and rejected the
unsigned loader with `Access Denied`. This proves the QEMU firmware path with
an explicitly enrolled test key. The `secureboot-uefi-image` target now
builds an initial signed kernel slot and Authenticode-signed loader from
operator-owned keys. Key rotation, revocation, physical firmware enrollment,
and AMD boot remain open.

The UEFI loader now allows a valid signed trial to recover from a damaged
confirmed package after persisting the reduced attempt count. On 2026-12-27,
`make secure-uefi-test` passed with OVMF and the QEMU EPYC-v4 profile. It
verified the recovery trial's durable attempt decrement, rejection of damaged
confirmed and trial packages, read-only-media fallback, trial exhaustion,
confirmation, and torn-record handling. This remains optional provisioned
UEFI behavior; it does not enable firmware Secure Boot, signed BIOS loading,
or physical power-loss guarantees.

## 2026-12-27 — TCP transport interoperability

TCP now negotiates classic ECN in active and passive handshakes, marks only
data packets ECT(0), carries IPv6 congestion marks into the stream, echoes CE
with ECE, reduces the congestion window, and sends CWR on the next data
segment. Host tests check frame codepoints, negotiation, duplicate ECE
handling and CWR. The same bounded state machine handles simultaneous open
with both endpoints initiating SYN; the independent peer verifies the SYN,
SYN-ACK and final ACK sequence under BIOS and UEFI. HTTP and HTTPS browser
QEMU tests cover the ordinary active handshake, and passive-open traffic is
also exercised. RFC 3168 extensions and full TCP conformance remain open.

## 2026-12-22 — Native terminal

- [x] Add a minimal windowed terminal with history, line editing, AFS commands and captured AEX output.
- [x] Add a hover-animated desktop icon, launcher entry and F5 shortcut.
- [x] Cover command parsing and path resolution on the host and exercise the terminal in QEMU.
- [x] Add private line-oriented child input and EOF, with QEMU coverage.
- [x] Add bounded pipelines and file redirection with streaming child I/O.
- [x] Add a native arcade collection with three interactive games and a desktop launcher.

## 2026-12-29 — Terminal session variables and AFS scripts

The terminal now stores up to 16 variables for the current session and expands
`$NAME` and `${NAME}` in ordinary command arguments. `source PATH` reads bounded
AFS scripts with comments, line-length checks and four-level nesting. Scripts
run in the same working directory and variable table as the terminal. They stop
and report an error if a command leaves a child or pipeline active. Host tests
cover variable bounds and malformed references; the desktop QEMU test exercises
variable expansion and a script from the development volume. Pipeline stage
arguments and input/output redirection paths now expand session variables within
their parsed words; expanded values cannot introduce new pipeline operators.
Host tests cover missing names, embedded operator characters and size limits.
The BIOS desktop test exercises variable-based append redirection and a variable
input path through a running pipeline. AFS scripts now support nested `if`,
`else`, and `fi` blocks using `defined`, `==`, and `!=` conditions; execution in
inactive branches is skipped. Looping and command exit-status conditions remain
open.

## 2026-12-29 — Window terminal caret blink

The windowed terminal caret now blinks against monotonic kernel ticks and
returns to the visible phase whenever a key arrives. Idle input waits use a
bounded event timeout so redraws continue without losing compositor messages.
Host tests cover interval boundaries and tick-counter wraparound; the desktop
QEMU test exercises terminal input, child processes and window close.

## 2026-12-29 — UEFI firmware failure injection

`make boot-failure-test` now uses disposable UEFI loader builds with test-only
wrappers around `AllocatePages`, `AllocatePool`, `GetMemoryMap` and
`ExitBootServices`. QEMU verifies both kernel and boot-info page allocation
failures, file-info pool allocation failure, memory-map retrieval failure and
persistent ExitBootServices failure against their stable boot codes. A
single injected stale map key must recover through a new map snapshot and
enter the ordinary kernel successfully. The normal and Secure Boot build paths
exclude the test wrappers. Repeated clean firmware boots and physical AMD
firmware behavior remain open.

## 2026-12-29 — Searchable desktop launcher

The taskbar launcher now filters its six installed apps by case-insensitive
substring as the user types. Up and Down move through visible results, Enter
opens the selected app, Backspace edits the query, Escape closes the menu, and
mouse selection remains available. Host tests cover filtering, visible-row
mapping and selection wraparound. The desktop QEMU script now exercises a
keyboard search for Terminal and keeps its mouse-launch checks. On 2026-12-29,
`make desktop-image-qemu-test` passed under UEFI QEMU with the search and
existing app launch, taskbar and window-control checks.

## 2026-12-29 — xHCI device addressing

The xHCI driver now resets one connected USB2 root port, installs its Slot and
Endpoint 0 contexts, issues `Address Device`, and reads the initial USB Device
Descriptor with a three-stage control transfer. `make xhci-qemu-test` passed
under BIOS and UEFI using QEMU 11.1.4: both runs addressed the attached keyboard
on port 5 at high speed and read its 18-byte `0627:0001` descriptor. The
addressed slot remains active. Multi-device management, configuration
descriptors, HID report parsing and input delivery remain open.

## 2026-12-29 — xHCI configuration and boot-HID discovery

Endpoint 0 now reads the Configuration Descriptor and sends no-data control
requests. The driver adds the interrupt-IN endpoint context through
`Configure Endpoint`, then completes `SET_CONFIGURATION` and HID
`SET_PROTOCOL(boot)`. High-speed and SuperSpeed endpoints with `bInterval` 1
through 16 are currently accepted. `make xhci-qemu-test` passed on BIOS and
UEFI; both runs found the QEMU keyboard at endpoint `0x81`, configured its
8-byte interval-7 endpoint, and completed both USB requests. The driver posts
one interrupt-IN transfer, polls xHCI events on the LAPIC timer, and re-arms the
TRB after a successful or short-packet completion. The host keyboard test
covers boot-report translation, modifiers, key de-duplication, and rollover.
QMP key injection under QEMU has not produced a verified Transfer Event;
end-to-end report delivery remains open.

## 2026-12-28 — AEX lifecycle and signed update regression

Corrected the multi-child AEX fixture to use an actually unknown task-right
bit and accept the documented READY, RUNNING, BLOCKED and EXITED status values
when a child advances before its parent queries it. `make afs-mount-test` and
`make test` passed. `make secure-uefi-test` passed the signed-slot confirmation,
attempt persistence, fallback and torn-record checks under OVMF; `make
update-qemu-test` passed signed-package verification and AFS staging/readback
cases under BIOS and UEFI. These remain host/QEMU results; physical AMD boot,
physical firmware Secure Boot enrollment and enforcement, and physical
power-loss behavior remain unverified.

## 2026-12-28 — TCP path MTU feedback

Added an end-to-end QEMU transfer that advertises a 1500-byte interface MTU,
captures an outbound TCP segment larger than 1280 bytes, injects a checksummed
ICMPv6 Packet Too Big containing its IPv6 header and first eight TCP bytes,
then verifies the stream retransmits smaller segments and reconstructs all
1500 application bytes. `make tcp-pmtu-qemu-test` and the existing
`make tcp-qemu-test` passed under BIOS and UEFI. The stream host test also
covers a small initial peer window opening after application data is queued.

- [x] Discover FADT reset and static S5 sleep data; expose init-only, delegable reboot and poweroff syscalls. Support legacy PM1 and HW-reduced System I/O sleep controls. Validate malformed-table rejection, capability denial and end-to-end standard reset/shutdown in BIOS and UEFI QEMU, including poweroff through the desktop terminal; synthetic host fixtures validate HW-reduced S5 parsing. AML method execution, HW-reduced System Memory/PCI registers and physical firmware behavior remain open.
