# Development guide

## Build locally

From the repository root:

```sh
./scripts/build.sh
```

The script assembles the BIOS stages, compiles the freestanding kernel, links the kernel ELF, emits a flat kernel image, builds the raw disk image, and checks basic image invariants. Artifacts are written to `build/` under this project.

Equivalent make targets:

```sh
make build
make test
make qemu-test  # requires QEMU, supports AETHER_QEMU=/absolute/path/to/qemu
make e820-test  # force and verify the BIOS incomplete-map rejection path
make uefi-build # requires mtools and dosfstools
make uefi-test  # also requires QEMU and OVMF firmware
make exception-test # requires QEMU, SeaBIOS, and OVMF; tests both boot paths
make high-memory-test # BIOS and UEFI with 2 GiB guest RAM
make virtio-blk-test # legacy VirtIO sector read/write using a disposable QEMU image
make virtio-net-test # legacy VirtIO NIC TX/RX through QEMU socket backend
make virtio-pci-qemu-test # block PCI interfaces and AFS reboot persistence
make virtio-pci-net-qemu-test # network PCI interfaces and IPv6 HTTP
make virtio-recovery-qemu-test # injected block and network reset recovery
make virtio-msix-qemu-test # MSI-X RX wakeup and polling fallback
make net-packet-test # host Ethernet II and IPv4 packet-validation cases
make afs-test # host-side AFS format, inspection, and corruption checks
make aex-test # host and kernel AEX v1 format validation
make afs-mount-test # BIOS QEMU AFS reads/writes, recovery, AEX execution, malformed-image rejection
make user-session-test # shell input/quoted AEX args, AFS listing/cat, task controls, services.cfg, and fallback cases
make preemption-test # BIOS QEMU CPU-bound parent/child PIT scheduling and zombie reaping
make blocking-input-test # BIOS QEMU blocked input, idle wake by UART IRQ4, and TASK_STATUS
make blocking-ipc-test # BIOS QEMU ring-3 IPC receive, sleep, sender wakeup, and message copy
make ipc-service-test # BIOS QEMU AEX sibling service, explicit IPC grants, and request/reply
make runtime-console-test # UEFI QEMU shell, multi-surface rendering, PS/2 input, cleanup, and pixels
make uefi-compositor-service-test # UEFI QEMU window service, input, pixels, and AFS editor save/discard
make editor-test                  # Host tests for the editor buffer and line endings
make desktop-test                 # Host tests for desktop settings and icon frames
make clean
```

`make test` rebuilds the BIOS image, checks its structure, and compiles/runs host tests for BIOS/UEFI map normalization, reserved-over-usable overlap precedence, allocation above 1 GiB, rejection of incomplete, partial, or overflowing firmware ranges, and compositor layer rendering. `make qemu-test` runs a time-limited BIOS boot with COM1 captured to `build/qemu-smoke.log`, requires the memory and compositor self-tests, flips one embedded kernel byte to confirm stage 2 rejects the image before handoff, then boots an isolated image that forces the E820 continuation path at the 64-entry boundary. That last check verifies that an incomplete map reaches the kernel diagnostic and leaves the allocator disabled. `make e820-test` runs only that case. `make uefi-test` builds a FAT32 EFI image and boots it under OVMF, checks the kernel marker and firmware type, and requires the UEFI physical-page allocator and compositor to initialize and pass their self-tests; it also confirms rejection of empty, truncated, and altered kernel files. `make high-memory-test` runs BIOS and UEFI guests with 2 GiB RAM and requires successful high-page allocation and mappings above 1 GiB. Set `AETHER_QEMU=/absolute/path/to/qemu`, `AETHER_OVMF_CODE=/path/to/OVMF_CODE.fd`, and `AETHER_OVMF_VARS=/path/to/OVMF_VARS.fd` for local emulator bundles. Standard smoke tests use QEMU 11.1.3, SeaBIOS/OVMF, the `qemu64` CPU profile, and 256 MiB guest RAM; the high-memory test uses 2 GiB. Set `AETHER_QEMU_CPU=EPYC-v4` to run BIOS boot, UEFI boot, framebuffer, and runtime-console smoke tests with QEMU's emulated AMD EPYC v4 profile. This exercises that emulated profile only; it is not physical AMD hardware evidence.
`make runtime-console-test` attaches a disposable AFS image with `init.aex` and two graphics AEX programs under UEFI. It enters `version` by PS/2 QMP input, checks visible text and a static caret, feeds `ESC[31m` and `ESC[0m` to verify SGR color pixels, composes two user-owned surfaces, verifies background focus denial, and checks that a key queued to a stopped overlay is not reassigned. It routes a later key and QMP-injected relative mouse movement/left click to the restored foreground surface, checks surface pixels, forces console scrolling over COM1, and verifies keyboard, mouse, and UART IRQ counts. It captures reproducible QEMU screenshots; it does not test physical displays.

`make uefi-compositor-service-test` builds freestanding C AEX programs plus the regular assembly `init.aex`, places them in a fresh disposable AFS image, and boots them under OVMF. `services.cfg` starts `compositor`; the shell then runs `start window-demo`, and init grants only the required sibling IPC directions and passes the compositor handle to the client. Screenshot checks verify the initial cursor's black tip and white fill, cursor movement and restoration, and 120x120 window edge pixels. A second overlapping client is raised with QMP and dragged by its title bar; pixel checks confirm focus colors, the window's new position, and preserved client content. The test then grabs the bottom-right resize grip, reduces and regrows the window, and verifies the new border, cleared/exposed desktop area, retained overlap pixels, and that removed content does not reappear after growth. The client sends an invalid oversized resize request and checks `-EINVAL` plus unchanged pixels, then requests a valid 90x90 size; screenshot checks confirm the new border, retained content, and exposed desktop. The test also observes the lower overlapping window through the moved window's old bounds. Serial markers prove focus loss/gain notifications and delivery of mouse and translated-key events. Five clients exit without `CLOSE`; screenshots verify exposed pixels are restored, and the fifth launch checks reclaimed window capacity. The test stops the compositor and exits the shell. Set `AETHER_QEMU_CPU=EPYC-v4` to use the emulated AMD profile. This does not test physical hardware or replace the kernel's final surface compositor.

`make exception-test` builds per-case BIOS and UEFI test artifacts under `build/exception-test/`, separate from normal build outputs. It requires vector 6 (`#UD`) and vector 0 (`#DE`) on both paths, general vector 14 (`#PF`) with CR2 `0x0000008000000000` on both paths, read-only 4 KiB write faults with CR2 `0x000000003f000000` on both paths, and vector 8 (`#DF`) with `DOUBLE FAULT IST=ok` on both paths. The dispatcher prints saved GPRs, RIP, CS, RFLAGS, and CR2 when relevant, then halts. No external IRQ is unmasked.

`make virtio-blk-test` creates a disposable 1 MiB raw image under `build/`, boots a BIOS test kernel with QEMU's transitional/legacy VirtIO block function, verifies a known sector, writes another sector, flushes, reads it back, and checks the resulting host image bytes. The test uses the legacy PCI interface, one queue, and 512-byte requests. The driver also supports modern VirtIO PCI capabilities. See [VirtIO PCI transport](VIRTIO_PCI.md) for the additional tests. No host partition is accessed. This is emulator evidence only.

`make net-packet-test` compiles the Ethernet, IPv4, and IPv6 parsers with strict host warnings. It checks header bounds, IPv4 options and checksums, IPv6 extension lengths and fragment metadata, and malformed packets. Parser self-tests run during BIOS and UEFI kernel startup. `make virtio-net-test` boots BIOS and UEFI QEMU with a transitional VirtIO-net PCI device. It checks kernel and Ring 3 transmissions at the host socket, injects IPv4 and IPv6 frames, and verifies the guest receives them. It also checks network capability denial, invalid user buffers, frame size limits, overlapping outputs, and client exit. The driver accepts Ethernet frames up to 1514 bytes; modern RX uses MSI-X notifications and legacy/non-MSI-X paths use timed polling. VLAN tags and physical NIC drivers remain unsupported. Ring 3 services implement bounded IPv4 DHCP/UDP and IPv6 control, DNS, UDP and TCP subsets; see [NETWORKING.md](NETWORKING.md) for protocol limits.

`make afs-test` runs host-side format/populate/inspect checks and corruption cases using temporary files. `python3 tools/afs.py format build/example.afs --size-mib 16` creates a new image; `python3 tools/afs.py put build/example.afs notes.txt ./notes.txt` adds a regular file to a validated image; `inspect` and `check` validate its metadata and file extents. `put` mutates the image in place and is not crash-atomic, so use disposable images. The formatter refuses to overwrite existing paths and neither command accepts a block device. See [AFS_V1.md](AFS_V1.md) for the layout and limits.

`make afs-mount-test` inserts a deterministic 9,000-byte payload into a disposable 1 MiB AFS image and attaches it to QEMU as a legacy VirtIO block device. The kernel checks reads and EOF, loads and executes AEX files, creates and replaces a file across QEMU boots, and recovers a prepared redo record. Its ring-3 child test receives READ on `payload.bin`, WRITE on `childout`, and EXECUTE on `smoke.aex`; it verifies those exact grants by launching and waiting for the named AEX, rejects access to other names and directory listing, and checks privilege-escalation errors. Host tools verify the resulting metadata and bytes; a corrupted superblock is rejected. Ring-3 AFS write calls require device `FLUSH`; physical storage and real power interruption have not been tested. `make afs-path-qemu-test` covers nested paths, scoped file/directory rights, persistence, and journal recovery under BIOS and UEFI; the path API also supports moving and deleting files and empty directories.

`make blocking-input-test` packages parent and worker AEX programs, then boots them under BIOS QEMU with PIT time-slicing disabled but UART IRQ4 enabled. The parent blocks in `CONSOLE_READ`; the worker prints and exits; a test-only serial marker confirms the kernel reached its idle loop; then the harness injects input and checks that the parent resumes, observes the child's `EXITED` status and exit value through `TASK_STATUS`, reaps it with `TASK_WAIT`, and exits cleanly. `make afs-mount-test` checks that the kernel-loaded AFS root can delegate read/execute rights, that a child cannot write or delegate unowned write access, and that unknown rights bits are rejected. `make user-session-test` verifies that legacy `TASK_CREATE` children receive no AFS read or write rights. These are QEMU checks; they do not provide physical-hardware validation.

`make aex-test` checks AEX packaging and malformed headers in Python and runs the same kernel AEX validator in a host C test. `make afs-mount-test` also packages ring-3 images, loads a root AEX and later runs a second copy through a filename-scoped execute capability, and tests a spawned child: filename errors, simultaneous sibling creation, status and wait by handle, parent/child IPC in both directions, `TASK_EXIT`, and resource reclamation. A modified checksum must be rejected. See [AEX_V1.md](AEX_V1.md) for the image contract.

## Run in QEMU

If you already have a QEMU x86 system emulator, run:

```sh
./scripts/run-qemu.sh
```

The BIOS launcher expects `qemu-system-x86_64` on `PATH` and boots `build/AETHER.img` as a legacy BIOS disk. `make uefi-build` separately creates `build/AETHER-UEFI.img`, a FAT32 EFI System Partition with `EFI/BOOT/BOOTX64.EFI` and `AETHER/KERNEL.BIN`.

To launch an AEX init program during BIOS startup, format a disposable AFS volume, package the example, add it as `init.aex`, and attach it with `AETHER_AFS_IMAGE`:

```sh
./scripts/build.sh
python3 tools/afs.py format build/dev-afs.raw --size-mib 16
as --64 -o build/init.o examples/init.S
objcopy -O binary --only-section=.text build/init.o build/init.bin
objcopy -O binary --only-section=.data build/init.o build/init.data
python3 tools/aex.py pack build/init.aex --code build/init.bin --data build/init.data \
    --bss-size 0 --stack-pages 2
python3 tools/afs.py put build/dev-afs.raw init.aex build/init.aex
AETHER_AFS_IMAGE=build/dev-afs.raw ./scripts/run-qemu.sh
```

The default sample shell checks ABI v1 and supports `help`, `version`, `ls [path]`, `cat <path>`, synchronous `run <root-aex>`, concurrent `start <root-aex> [args...]`, `start-read <root-aex> [args...]` with AFS read access, `start-net <root-aex> [args...]` with network access, `edit <root-file>` with file-scoped access through the windowed [editor](EDITOR.md), `settings` for [desktop settings](DESKTOP.md), `status` to query retained child handles, `reap` to release handles for children that have already exited without blocking on active ones, `wait N` to wait for the current child index N shown by `status`, `stop N` to terminate and reap one direct child, bare `wait` to block until all retained children exit and print `no children` when the list is empty, and `exit` through COM1 or an optional PS/2 keyboard. Before showing the prompt, init reads the optional `services.cfg` root file and starts its newline-separated AEX names with no AFS rights except for the compositor’s read access to `desktop.cfg`. The format and limits are in [SERVICES.md](SERVICES.md). `run` creates an AEX child with no AFS rights and waits for its exit result; `ls`, `cat`, `mkdir`, `rm`, `rename`, and the `edit` launcher parse single or double quotes and backslash escapes in paths. The AEX launch commands accept up to eight 63-byte arguments with the same quoting rules. Each shell path token is capped at 96 bytes and each AFS component at 56 bytes; AFS itself supports longer paths when applications use the syscall directly. The shell retains up to four handles for `start`, matching the kernel direct-child limit; the BIOS test starts four children concurrently, checks rejection of a fifth, queries each state, reaps exited children, confirms `reap` returns while a slow child stays registered, waits for one selected child while retaining its active sibling, stops a CPU-bound child, starts a replacement after reaping it, and confirms a child cannot terminate its parent. The kernel-loaded `init.aex` owns root AFS read/write/execute and network rights. It can delegate global subsets with `TASK_CREATE_WITH_RIGHTS` or exact filename capabilities with `TASK_CREATE_WITH_CAPS`. The single-CPU scheduler uses a 100 Hz PIT on the remapped 8259 PIC to preempt runnable ring-3 tasks; COM1 receive uses IRQ4 and optional PS/2 input uses IRQ1, both with kernel byte rings; other IRQs remain masked. `CONSOLE_READ` blocks its caller while waiting, so other runnable tasks continue; the kernel idles with interrupts enabled if none are ready, and either IRQ4 or IRQ1 wakes a waiting reader. The translated set-1 keyboard map supports US ASCII, Shift, Caps Lock, Backspace, Enter, and Tab. The keyboard controller is optional, and unsupported layouts and extended keys are not mapped. `make user-session-test` verifies serial and QMP-injected keyboard input over IRQ4 and IRQ1, child state queries, concurrent child launch/reaping, and default-deny child access; `make afs-mount-test` checks filename-scoped rights, delegation, denial, and attempted escalation; `make preemption-test` verifies CPU-bound parent/child ordering; `make blocking-input-test` verifies blocked input, child status/reaping, and the idle-to-task wake path.

The kernel emits a basic COM1 marker so automated checks can detect entry without inspecting the VGA screen. `docs/KERNEL_IMAGE_FORMAT.md` defines the image header checked by both boot paths. The UEFI loader passes firmware type and memory-map location/size/descriptor details in `struct aether_boot_info`; the kernel uses these descriptors for its initial page allocator. Tests across additional emulated CPU profiles and physical AMD hardware remain open.

BIOS startup gathers up to 64 E820 records; if firmware indicates more remain, the kernel disables the allocator rather than using an incomplete map. UEFI startup consumes conventional-memory descriptors. Separate firmware readers convert both formats into a versioned AETHER region list, which feeds the bitmap allocator through 4 GiB and reserves low memory plus kernel and boot metadata. After installing the kernel-owned map, every newly allocated page is cleared; startup checks dirty and recycled pages below and above 1 GiB. The allocator and page-table manager have no internal locks. During user sessions, kernel dispatch serializes their use with the global kernel lock described in [SMP](SMP.md). NX is a CPU requirement and is enabled through CPUID/EFER. Static kernel text is read-only executable, rodata read-only NX, and data+BSS read/write NX. User regions default to NX and allow explicit read-only executable mappings; writable+executable permissions are rejected. Address-space roots share the supervisor kernel map and support user mappings, CR3 activation, unmap, and private-table teardown. A shared supervisor-only 64 MiB kernel arena supports up to 16 owned, guarded read-only or read/write NX regions; read-only regions also protect their physical identity aliases. The kernel heap builds on guarded NX kernel regions, uses 16-byte-aligned first-fit blocks, splits and coalesces them, grows on demand, and releases empty secondary regions. It has no internal lock. User-session kernel dispatch serializes access as described in [SMP](SMP.md). BIOS and UEFI QEMU tests exercise these permissions, heap growth/release, CPL3 protection faults, and syscall ABI v1. The kernel runs two built-in isolated tasks and can load AEX v1 programs from a mounted AFS volume into a fixed twelve-slot pool, leaving ten slots for user AEX tasks. Ring-3 AEX tasks can create up to four direct children using validated AFS filenames; parent and child handles authorize bounded IPC. The scheduler switches on syscalls and preempts runnable ring-3 tasks with local 100 Hz timers during normal AFS user sessions. The bootstrap CPU supports PIT fallback. Kernel dispatch is serialized across CPUs, as described in [SMP](SMP.md). Normal startup attempts to load `init.aex` from AFS and falls back to the kernel console if no usable init program is present. See [SYSCALL_ABI.md](SYSCALL_ABI.md) and [AEX_V1.md](AEX_V1.md). Physical memory above 4 GiB remains unmanaged.

## Physical hardware policy

Both images are development artifacts, not installers. Do not write them to an internal drive. A physical test should use reviewed removable media only after repeatable UEFI checks, recovery instructions, and image checks are complete. Record motherboard, firmware, CPU model, memory map, and exact image digest in a test note; never treat one machine as proof of general AMD compatibility.

## Debugging checklist

1. Confirm `scripts/build.sh` reports the image layout and expected sizes.
2. Inspect the first sector signature with `od -An -tx1 -j510 -N2 build/AETHER.img`; expected bytes are `55 aa`.
3. Check the ELF entry and segments with `readelf -h -l build/kernel.elf`.
4. In QEMU, use a minimal PC machine and `qemu64` CPU profile first; avoid adding graphics and network devices until kernel entry is confirmed.
5. If the screen stays blank, inspect `build/qemu-smoke.log` first; it captures the COM1 boot marker.
6. If the machine resets, inspect mode-transition assembly, CPU feature checks, GDT descriptors, CR3 contents, and the exact target address of each far jump.

`make virtio-prefetch-qemu-test` verifies block read-ahead, MSI-X completion, polling fallback and write coherence on disposable BIOS/UEFI AFS images. See [VirtIO PCI transport](VIRTIO_PCI.md).
