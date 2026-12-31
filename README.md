# AETHER OS

AETHER OS is an experimental, independent x86-64 operating system project. Its kernel, boot path, system interfaces, and user environment are intended to be designed for AETHER rather than inherited from Linux, Windows, or a BSD system. It follows hardware and firmware standards where interoperability requires them.

The project is being built as a long-running system, with small milestones that can be inspected and tested. The kernel boots through two original paths: a custom BIOS bootstrap and an AetherBoot UEFI application. Both paths enter 64-bit mode and report kernel and CPU information over COM1; UEFI also hands off its GOP framebuffer for the kernel's first graphical boot console.

## Current state

**The BIOS and UEFI boot paths, memory foundation, CPL3 boundary, multiprocessor task scheduling, journaled AFS kernel writes, and AEX executable loading pass their current checks. Physical hardware remains untested.** QEMU’s `qemu64` profile reports `AuthenticAMD`; that is an emulated CPU identity, and physical AMD hardware still needs testing.

| Component | Current evidence | State |
| --- | --- | --- |
| BIOS stage 1 | Custom 512-byte x86 bootstrap, BIOS extended disk reads | QEMU boot passed |
| Stage 2 | Checks CPUID, creates a temporary identity map, enters long mode | QEMU boot passed |
| Kernel | Freestanding x86-64 C/Assembly, own GDT, exception IDT, TSS, double-fault IST stack, central BSS clear, VGA and COM1 output | `#UD`/`#DE`, `#PF`, and `#DF`/IST pass in BIOS and UEFI QEMU |
| UEFI boot | Original PE32+ loader reads `AETHER/KERNEL.BIN`, captures the memory map, exits boot services, and hands off versioned metadata | QEMU/OVMF smoke test passed |
| PCI and USB controller discovery | Bounded PCI inventory, per-slot xHCI setup and boot-keyboard/mouse HID input | BIOS QEMU verifies simultaneous keyboard and mouse reports with i8042 disabled; hotplug, UEFI input delivery and physical AMD USB remain untested; see [xHCI status](docs/XHCI.md) |
| VirtIO block | Legacy and modern PCI block devices, one queue, transfers up to 4 KiB, MSI-X read-ahead completion and negotiated `FLUSH` support | BIOS/UEFI QEMU AFS persistence passed on legacy, transitional and modern devices; physical disks untested |
| NVMe and GPT | [NVMe PCIe](docs/NVME.md) read/write/flush, MSI-X completion with polling fallback, and [GPT volumes](docs/GPT.md) with bounded partition I/O | BIOS/UEFI QEMU covers 512-byte and 4 KiB NVMe blocks, completion wakeups, fallback, partition isolation and recovery; physical disks untested |
| GPT system disk | [BIOS and UEFI system image](docs/SYSTEM_DISK.md) with BIOS, EFI and AFS partitions, boot-volume identification and desktop | SeaBIOS and OVMF boots from VirtIO and NVMe; unrelated and duplicate disks checked |
| Networking | Legacy and modern VirtIO-net, IPv6 neighbor and router discovery, SLAAC, UDP, bounded TCP, DNS AAAA resolution with TCP fallback, and browser HTTP/HTTPS | BIOS and UEFI QEMU tests exercise independent peers, retransmission, DNS framing, TIME-WAIT and browser redirects; physical NICs and full TCP conformance remain open |
| AFS v1 | Host tools; hierarchical path listing, file reads, and journaled create/replace/move/delete operations from ring 3 | BIOS and UEFI QEMU cover multi-block I/O, nested directories, persistence, permissions and journal recovery; physical storage and power-loss behavior remain open |
| AEX v1 | Bounded flat x86-64 executable format, CRC validation, separate RX/RW-NX mappings, guarded stack, fixed kernel task pool | Host format tests and BIOS QEMU load/exit plus damaged-image rejection pass |
| Kernel image validation | Versioned header, exact file/memory bounds, and FNV-1a corruption check on both boot paths | Positive boots and corrupt-image rejection passed in QEMU |
| UEFI GOP console | Versioned boot-info v6 handoff, bounded RGBX/BGRX validation, static boot screen, caret, 16-color ANSI SGR, and scrolling ring-3 text console | `make runtime-console-test` checks text, caret, color, and scrolling pixels under OVMF; physical displays remain untested |
| AEX graphics and input | One kernel-owned surface per task; copied ARGB updates; foreground PS/2 keyboard and relative mouse events | UEFI EPYC-v4 QEMU checks composition, input focus/delivery, cursor pixels and movement, and surface cleanup; BIOS GOP and physical-display support remain untested |
| Console input | Buffered COM1 IRQ4 and optional PS/2 IRQ1 with translated set-1 US keyboard input | BIOS QEMU QMP test enters `version` and `exit` from keyboard and verifies IRQ1 counts; physical keyboards remain untested |
| AMD host CPU | `make host-kvm-test` uses KVM host CPUID, tests AMD `topoext` with a virtual 2x2 topology, and checks four-vCPU startup in BIOS/UEFI | Passed on AMD Ryzen Z2 A (family 23/model 144); this is hardware-accelerated VM evidence, not bare-metal validation |
| Physical and virtual memory | UEFI/E820 allocator, 4 GiB identity map, NX-backed kernel sections, guarded kernel heap, separate user roots, CPL3 syscall and fault recovery | BIOS and UEFI QEMU checks pass through 2 GiB RAM; memory above 4 GiB and bare-metal AMD behavior remain untested |
| Cooperative user tasks and IPC | Bounded AEX task creation, immediate-child wait/status/terminate, parent/child handles, up to four direct children, copied IPC, exit cleanup, and global or filename-scoped AFS rights | BIOS QEMU checks status, wait/reap/terminate, exact-name grants, sibling denial, and escalation rejection |
| User shell and startup | COM1 and optional PS/2 input, bounded quoted/escaped parsing for AFS paths, AEX arguments, child indexes and supervisor names; synchronous `run <aex> [args...]`, concurrent `start <aex> [args...]`, read-only `start-read <aex> [args...]`, network access with `start-net <aex> [args...]`, child management, and optional [`services.cfg`](docs/SERVICES.md) startup list | BIOS QEMU checks argument passing and malformed input, service bounds, default-deny and read-only launches, quoted/escaped `wait`/`stop` and `svc` operands, child state/reap, COM1 IRQ4 and QMP keyboard IRQ1 input, and clean session exit |
| Secondary processors | [xAPIC startup](docs/SMP.md), per-CPU GDT/TSS and stacks, local timer interrupts, and user task scheduling | BIOS/UEFI QEMU with 1, 2, 4 and 8 CPUs passes startup checks. Four-CPU sessions verify concurrent user tasks and desktop interaction. |
| LAPIC, PIT and COM1 interrupts | Calibrated xAPIC periodic timer with 100 Hz target, legacy PIT/PIC fallback, and UART receive on IRQ4 | BIOS/UEFI QEMU verifies timer preemption in both modes; shell tests verify IRQ4 input |
| User-space window service | Optional `compositor` service, reusable window and basic text headers, a read-only AFS file manager, and a [per-file text editor](docs/EDITOR.md) | `make uefi-compositor-service-test` verifies compositor behavior, file access restrictions, keyboard selection, and editor save/discard under OVMF/QEMU |
| Desktop | [Fullscreen wallpaper and taskbar](docs/DESKTOP.md), six original hover-animated icons, window switching, persistent themes, reduced motion, a [native terminal](docs/TERMINAL.md) and [AETHER Arcade](docs/ARCADE.md) | BIOS/VBE and UEFI/GOP QEMU check wallpaper pixels, launcher, taskbar and application input |
| Service supervision | [Optional supervisor](docs/SERVICES.md) with AEX arguments, restart policies, persistent logs, and ACL-controlled service discovery and IPC | `make services-qemu-test` checks policies, permissions, arguments, reboot persistence, revocation, reconnection, and quoted/escaped shell service names |

![AETHER's UEFI GOP boot console in QEMU](docs/assets/aether-uefi-gop-qemu.png)

The same GOP path renders the AEX shell after AFS startup:

![AETHER's UEFI shell running in the GOP console](docs/assets/aether-uefi-runtime-console-qemu.png)

The console also handles basic ANSI foreground colors:

![AETHER's UEFI shell rendering ANSI color in QEMU](docs/assets/aether-uefi-console-ansi-qemu.png)

See [the roadmap](docs/ROADMAP.md) for milestones and acceptance criteria, [the syscall ABI](docs/SYSCALL_ABI.md) for the current ring-3 boundary, [the AEX window UI guide](docs/USERSPACE_UI.md) for reusable client helpers and the file manager, [AEX v1](docs/AEX_V1.md) for the executable format, [the kernel image format](docs/KERNEL_IMAGE_FORMAT.md) for its header and checksum, and [development notes](docs/DEVELOPMENT.md) for build and run instructions.

## Desktop examples

These frames were captured from the AETHER framebuffer in QEMU. The browser
form example uses the test fixture and shows the submitted query in the
address bar.

![AETHER desktop and taskbar](docs/assets/aether-desktop-iceberg.png)

| Terminal | Arcade |
| --- | --- |
| ![AETHER terminal](docs/assets/aether-terminal-qemu.png) | ![AETHER Arcade](docs/assets/aether-arcade-qemu.png) |

![AETHER Web after a GET form submission](docs/assets/aether-browser-submitted.png)

The first storage format and tools are documented in [AFS v1](docs/AFS_V1.md). The formatter creates new image files exclusively. Ring-3 programs can read files by offset and use journaled path operations to create, replace, move, or remove files and empty directories when the block device supports `FLUSH`. Each call is capped at 64 KiB. AFS rights belong to each task; the root `init.aex` can delegate global rights or exact-file capabilities when creating a child. BIOS and UEFI startup attempt to mount an attached VirtIO or NVMe AFS volume and run its root-level `init.aex`. Raw images and validated GPT partitions are supported. Missing devices or init files fall back to the kernel console path. Physical storage and power-loss behavior remain untested.

## Run the desktop

The [development launcher](docs/LAUNCHER.md) rebuilds AETHER and opens it in a
QEMU window. Source the Bash environment once per shell, then run `aether`.
Guest files persist across launches and source updates.

```bash
source scripts/aether-env.sh
aether
```

## Build

Host prerequisites: Bash, GNU binutils (`as`, `ld`, `objcopy`), GCC with x86-64 freestanding support, Python 3, and standard core utilities. No third-party code or network download is required for the current build.

The host test suite also requires Python's `cryptography` package for signed
update tests. Wallpaper and icon authoring tools use Pillow. The checked-in
artwork can be compiled without Pillow.

GitHub Actions runs the complete host regression suite on pushes and pull
requests. A separate QEMU job boots the desktop directly and from a GPT system
disk under BIOS and UEFI, then checks xHCI controller discovery, high-speed HID,
full-speed keyboard/mouse input, and full-speed hotplug under both firmware
paths using the EPYC-v4 CPU model. These checks validate emulated firmware paths;
they do not establish compatibility with physical AMD systems or USB devices.

```sh
./scripts/build.sh
make test
make qemu-test
make e820-test # optional BIOS incomplete-map rejection case
make exception-test # CPU exceptions and read-only page faults on BIOS and UEFI
make high-memory-test # BIOS and UEFI with 2 GiB guest RAM
make virtio-blk-test # legacy VirtIO read/write against a disposable QEMU image
make virtio-pci-qemu-test # legacy, transitional and modern AFS persistence
make virtio-net-test # legacy VirtIO NIC TX/RX against QEMU socket backend
make virtio-pci-net-qemu-test # HTTP over all three VirtIO-net PCI interfaces
make virtio-recovery-qemu-test # reset and recovery under BIOS and UEFI
make virtio-msix-qemu-test # RX interrupts and polling fallback
make tcp-qemu-test dns-qemu-test # IPv6 TCP and DNS exchanges under BIOS and UEFI
make random-qemu-test # RDRAND enabled and disabled
make net-packet-test # Ethernet II and IPv4 host packet-validation cases
make afs-test # host-side AFS image format and corruption checks
make aex-test # host and kernel AEX v1 image validation
make afs-mount-test # BIOS QEMU AFS reads/writes, recovery, AEX load/exit, malformed-image rejection
make user-session-test # serial/keyboard shell, concurrent AEX control, service startup, and fallback cases
make runtime-console-test # UEFI GOP text, AEX surfaces, PS/2 keyboard/mouse events, cleanup, and QEMU pixels
make uefi-compositor-service-test # UEFI QEMU compositor windows, input routing, and pixel checks
make lapic-qemu-test # BIOS/UEFI LAPIC and PIC fallback preemption
make ioapic-qemu-test # I/O APIC routing, input and PIC fallback
```

The BIOS raw disk image is written to `build/AETHER.img`. All generated files stay inside this repository's `build/` directory. The UEFI image additionally needs `mkfs.fat`, `mtools` (`mmd`, `mcopy`), and GNU binutils:

```sh
make uefi-build
make uefi-test  # requires QEMU and OVMF
```

Set `AETHER_QEMU`, `AETHER_OVMF_CODE`, and `AETHER_OVMF_VARS` to use local emulator and firmware files. `make uefi-test` boots a disposable copy of the OVMF variable store and checks the serial marker, firmware type, GOP dimensions/stride/pixel format, NX/region self-tests, and rejection of empty, truncated, and altered kernel files.

If `qemu-system-x86_64` is available:

```sh
./scripts/run-qemu.sh
```

The BIOS image uses a legacy boot path. Stage 1 loads a fixed 512-sector payload in eight 64-sector BIOS reads. Stage 2 reserves its first 4 KiB and the embedded flat kernel has a 252 KiB slot. Its hash loop advances across 64 KiB segments. The separate UEFI image uses a FAT32 EFI System Partition and loads the kernel from a file, so it has no fixed kernel slot in that payload.

The kernel replaces the firmware-provided code/data selectors with its own GDT, clears BSS, loads a TSS, and installs diagnostic handlers for the 32 architectural exception vectors. Double fault uses a dedicated IST stack. The bitmap allocator normalizes UEFI conventional-memory descriptors and BIOS E820 records, manages physical pages below 4 GiB, and runs allocation/free checks including high-page allocation when memory above 1 GiB exists. After the kernel-owned map is installed, new pages are cleared and checked after reuse. Reserved firmware ranges win overlaps. The kernel installs its own supervisor identity map through 4 GiB using 2 MiB pages, splits mappings into 4 KiB leaves, reclaims empty and coalesced leaf tables, and enables CR0.WP. NX is enabled on CPUs that advertise support. Kernel text is read-only executable, rodata is read-only NX, and data+BSS is read/write NX. User mappings default to NX and allow execution only by explicit policy. Address spaces share the supervisor kernel map and track up to 16 user regions with optional unmapped guards. A shared 64 MiB kernel arena supports up to 16 guarded read-only or read/write NX regions and protects the identity alias of read-only pages. The aligned kernel heap grows over those regions, coalesces freed blocks, and releases empty secondary regions. QEMU tests verify section permissions, region guards and lifetime, heap growth/reclamation, user NX instruction faults, and separate data in equal virtual addresses across two roots. Syscall ABI v1 provides version query, bounded console input/output over COM1 and PS/2, cooperative yield, child wait, status and termination, bounded IPC, task exit, AEX task creation with global or filename-scoped AFS rights, and bounded AFS read/write/list from ring 3. The root `init.aex` has global AFS rights; legacy child creation grants none, and children can receive global subsets or capabilities for up to eight exact root filenames. A named capability does not allow directory listing. An attached AFS volume can launch `init.aex` during normal firmware startup; the initial shell supports `help`, `version`, `ls`, `cat <root-file>`, `run <root-aex>`, `start <root-aex>`, `status`, `reap`, `wait [N]`, `stop N`, and `exit`. `reap` collects only children already in `EXITED`, freeing a child slot without waiting for active children; `wait N` blocks for one currently listed child and retains the others, while `wait` without an argument blocks until all retained children exit; `stop N` terminates and reaps one listed child or reports that it already exited. The kernel uses 100 Hz local APIC timers to rotate runnable ring-3 tasks across CPUs, with a PIT/PIC fallback on the bootstrap CPU. COM1 and optional PS/2 interrupts buffer input on the bootstrap CPU. `CONSOLE_READ` blocks only its calling task while waiting for bytes; other runnable tasks continue, and the kernel idles with interrupts enabled when none are ready. Missing devices or init files return to the kernel console path. Other PIC IRQs remain masked; the keyboard driver supports translated set-1 US ASCII and optional controller detection. IPC supports nonblocking and caller-blocking receives, send-only grants between sibling tasks, and optional sender-handle reporting; each mailbox holds up to eight messages. NX is a CPU requirement; physical memory above 4 GiB remains unmanaged. BIOS E820 enumeration is capped at 64 records and an incomplete map disables the allocator. Ordinary images are not built with deliberate faults.

## Hardware direction

The initial CPU target is AMD64/x86-64, with AMD processors as the first physical-hardware validation target. The first direct-hardware milestone will use a conservative x86-64 CPU feature baseline and a firmware-provided framebuffer before attempting native AMD GPU acceleration. A CPU being AMD64-compatible does not provide a GPU, Wi-Fi, storage, ACPI, or USB driver automatically.

Do not write either image to a physical disk or attempt to install it on a computer yet. QEMU/OVMF does not validate a real motherboard, AMD CPU configuration, graphics output, storage, or recovery path. Future hardware trials need a separately reviewed removable-media workflow and recovery plan.

## Design boundaries

- The kernel and AETHER services are original project code; standards such as x86-64, BIOS/UEFI, PCIe, ACPI, Ethernet, IP, and HTTP are compatibility contracts, not borrowed operating-system implementations.
- The UEFI executable will necessarily use the PE/COFF container understood by UEFI firmware. That format does not make it a Windows program.
- [AETHER Web](docs/BROWSER.md) opens local HTML files and fetches HTTP and restricted-profile HTTPS documents over IPv6. HTTPS requires an operator-provisioned trust bundle. Its native renderer supports a bounded subset of HTML and CSS. Broader TLS compatibility, independent security review, JavaScript, images, native graphics drivers and a general-purpose desktop remain open.
- The proposed component names and format names remain provisional until their specifications and implementations stabilize.
- A project license has not been selected yet.

## Repository layout

```text
boot/       BIOS bootstrap source and linker layouts
uefi/       minimal UEFI ABI declarations and original firmware loader
kernel/     freestanding kernel entry point and initial C kernel
docs/       architecture, development, status, and milestone notes
scripts/    local build, image checks, and emulator smoke tests
build/      generated artifacts; ignored by Git
```

For secondary processor startup and its current scheduling limits, see [SMP](docs/SMP.md).

## Signed update packages

AETHER includes a provisioned-key AEX verifier and an explicit
candidate-only staging path. Boot activation and persistent rollback
protection remain under development. See [Signed update packages](docs/UPDATES.md)
for the format, build commands, trust limitations and QEMU tests.


## Signed UEFI boot slots

An optional provisioned UEFI loader verifies signed kernel packages and
tracks trial attempts across two redundant records. See
[Signed UEFI boot slots](docs/BOOT_SLOTS.md) for provisioning, manual
confirmation, verification and trust limitations.
