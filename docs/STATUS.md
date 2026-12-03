# AETHER OS — session status

Date: 2026-12-03

## Goal

Build an independent x86-64 operating system, initially aimed at AMD computers. The source is original project code and follows firmware and hardware standards where interoperability requires them. This is a long-running project; the current artifacts are development images, not an installer.

## Confirmed state

- Custom BIOS stage 1 and stage 2 boot a freestanding kernel through QEMU/SeaBIOS.
- The original UEFI PE32+ loader reads a separate kernel file, captures the UEFI memory map, exits boot services, and enters the kernel under QEMU/OVMF. BIOS and UEFI startup also enumerate PCI configuration mechanism #1 read-only, with up to 128 recorded functions.
- Both paths validate the versioned kernel image header and FNV-1a corruption check. BIOS rejected a changed embedded kernel; UEFI rejected empty, truncated, and changed kernel files.
- Kernel entry installs an AETHER GDT, reloads CS and data selectors, clears the linker-defined BSS range before switching to the kernel stack, and calls C only after that initialization. The kernel creates a TSS and IDT and provides a dedicated IST stack for vector 8.
- The kernel is compiled with `-mgeneral-regs-only` until FPU/SIMD state management is defined. Maskable external interrupts remain disabled.
- The linker now defines `kernel_end` after all BSS objects. The sealed kernel header reports a 630,784-byte memory span, so UEFI reserves the bitmap allocator, page tables, and device-driver state before handoff; BIOS reservation uses the same full span.
- `make exception-test` builds isolated per-case BIOS/UEFI images. `#UD`, `#DE`, general `#PF`, read-only 4 KiB write `#PF`, and `#DF` with `DOUBLE FAULT IST=ok` pass on both firmware paths.
- Exception diagnostics print RIP, CS, RFLAGS, all saved general-purpose registers, and CR2 for page faults before halting.
- The two-bitmap physical allocator converts UEFI conventional descriptors and BIOS E820 records into a versioned AETHER region list, manages pages below 4 GiB, and applies reserved firmware ranges after usable ranges so reservations win overlaps. Its startup test runs 32 rounds of 16 unique allocations, frees them in reverse order, checks free-count restoration, and rejects invalid frees. When RAM above 1 GiB exists, it also allocates and frees a high physical page. BIOS marks an incomplete 64-record enumeration and disables the allocator instead of trusting a truncated map.
- The kernel replaces firmware page tables with its own PML4, PDPT, and four page directories, identity-mapping 0–4 GiB with supervisor 2 MiB pages. It splits large pages into 4 KiB entries for supervisor map/unmap and translation, invalidates TLB entries, and enables CR0.WP. Empty leaf tables are freed; contiguous uniform leaf tables coalesce back into a 2 MiB map and are returned to the allocator. The startup test covers both reclamation paths, a virtual address above 1 GiB, and the 4 GiB map boundary on BIOS and UEFI. Read-only writes also fault with the expected CR2.
- After the kernel map is active, each new allocator page is zero-filled before return. BIOS and UEFI startup tests dirty, free, and reacquire a low page and a page above 1 GiB, verifying every 64-bit word is cleared.
- Address-space support creates independent roots with a shared supervisor-only 0–4 GiB kernel map and a bounded 4–512 GiB user window. BIOS and UEFI startup tests map the same user virtual address to separate physical pages, switch CR3, verify the contents stay isolated, unmap the pages, reclaim empty tables, and destroy both roots. A minimal CPL3 image writes to a user page, returns through `int 0x80`, faults on an unmapped stack guard, resumes at a controlled user label, then faults on a supervisor-page read. The kernel checks both `#PF` codes and CR2 values, saved privilege state, and stored data. Teardown releases page-table pages, not caller-owned data frames.
- Each address space tracks up to 16 user regions, enforces read/write/execute policy without allowing writable+executable pages, and reserves optional unmapped guards. User mappings default to NX; executable permission is explicit. Region removal leaves caller-owned frames intact.
- NX is enabled only after CPUID reports support. The kernel maps linker-delimited text read-only/executable, rodata read-only/NX, and data+BSS read/write/NX, with CR0.WP enforcing supervisor read-only pages. Separate roots share a supervisor-only high kernel arena. Its first 64 MiB supports up to 16 owned regions with one unmapped guard page on each side; regions are read/write or read-only and always NX. Read-only allocations also have their low identity aliases made read-only until region destruction. Startup verifies section permissions, guard gaps, high-address writes, visibility across CR3 switches, read-only aliases, and release.
- CPL3 executes from an explicitly executable page, writes to NX data, recovers from an unmapped stack guard, attempts instruction fetch from the NX data page, then verifies the supervisor-read fault. The handler checks the instruction-fetch page-fault bits and CR2 before resuming at a controlled user label.
- The kernel heap uses 16-byte-aligned first-fit blocks backed by supervisor-only NX regions with guard pages. It splits blocks, coalesces adjacent frees, grows on demand, zeroes `calloc` results, rejects overflow/invalid/double frees, and releases empty secondary regions while keeping one warm region. It remains single-CPU and unsynchronized.
- A minimal transitional/legacy VirtIO block driver matches PCI ID `1af4:1001`, enables I/O and bus mastering for that matched function, allocates its split queue from contiguous pages, and performs synchronous 512-byte sector requests. The QEMU acceptance test reads a known sector, writes and rereads another, then verifies persisted bytes from the host. No host partition is accessed.
- AFS v1 now has host format/populate/inspect/check tools and a kernel read-only mount, root-file lookup, and bounded content reads. The kernel validates primary and backup superblocks, disk geometry, bitmap checksum/reservations, root and file inode fields/checksums, directory entries, extents, and allocation bits. It is capped at 4 GiB in the kernel, even though the host image tool supports images up to 1 TiB.
- AEX v1 defines a bounded flat x86-64 executable image with CRC-32 validation, separate read-only/executable code and read/write/NX data, zero-initialized BSS, and a guarded user stack. The kernel loads AEX files from mounted read-only AFS into a fixed eight-slot task pool. A BIOS QEMU integration test launches two copies in separate address spaces, checks initialized data and zeroed BSS, verifies exit cleanup, and rejects a checksum-damaged executable.
- Syscall ABI v1 defines version query, bounded COM1 output, cooperative yield, bounded copied IPC, and task exit. The kernel validates user ranges page by page; the IPC test rejects an invalid peer handle, unmapped send range, and oversized message, exchanges messages in both directions, and verifies that page tables and user code/stack frames are released at exit. General task creation and executable loading are not implemented.
- QEMU's `qemu64` profile reports `AuthenticAMD`, which is emulator-provided. No physical AMD machine has been tested.

## Verification run

Using the local QEMU 11.1.3 bundle, SeaBIOS and OVMF, `qemu64`, and 256 MiB guest RAM:

- `make test` passed.
- Host memory-map tests passed for BIOS/UEFI reserved-range overlap precedence and rejection of incomplete, partial, or overflowing maps.
- A dedicated QEMU image forced the E820 64-entry truncation branch; the kernel booted, reported the incomplete map, and did not initialize the allocator.
- BIOS and UEFI serial logs report these passing markers: `Virtual memory self-test: PASS`, `Address-space isolation self-test: PASS`, `Kernel NX and region lifecycle self-test: PASS`, `Kernel heap self-test: PASS`, `AETHER CPL3 console write: PASS`, `Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS`, and `Cooperative task switching and isolated IPC self-test: PASS`, plus `AETHER PCI inventory devices=... complete`. The checks cover kernel section permissions, guarded kernel allocations, heap growth/reclamation/coalescing, address-space isolation, CPL3 protection faults, and two-way IPC plus task teardown.
- `make qemu-test` passed the normal BIOS boot, damaged-kernel rejection, and E820 truncation case.
- `make exception-test` passed `#UD`, `#DE`, general `#PF`, read-only `#PF`, and `#DF`/IST on BIOS and UEFI using the local QEMU bundle configured through `AETHER_QEMU`.
- `make uefi-test` passed normal UEFI boot and rejected empty, truncated, and changed kernel files.
- UEFI QEMU with 256 MiB reported 51,951 allocator-managed conventional pages and 51,536 free pages (201 MiB), then passed the allocator, page-zeroing, VM, address-space, region, heap, task, and CPL3 self-tests.
- BIOS QEMU reported 65,407 allocator-managed pages and 64,992 free pages (253 MiB), then passed the same allocator, VM-region, and CPL3 tests.
- `bash -n scripts/*.sh` passed.
- `make high-memory-test` passed on BIOS/SeaBIOS and UEFI/OVMF with 2 GiB guests. BIOS reported 262,112 free pages above 1 GiB; UEFI reported 252,614. The allocator startup test requires and exercises a successful allocation/free in that range; page-zeroing, VM, heap, syscall ABI, and CPL3 tests pass in both 2 GiB configurations.
- `make virtio-blk-test` passed with the bundled QEMU 11.1.3 and `disable-modern=on`: guest read/write/read-back succeeded on sectors 7 and 8 of a disposable 1 MiB raw image, and host-side verification confirmed the sector 8 data persisted.
- `make aex-test` passed four host-side format tests and a C host test of the same AEX validator linked into the kernel.
- `make afs-test` passed 13 host-side tests covering formatting, inserting empty and non-empty files, separate extents, refusal of existing paths/symlinks/duplicate or unsafe names, size validation, truncation, and metadata corruption.
- `make afs-mount-test` passed two BIOS QEMU boots: the kernel mounted a valid AFS image read-only, found and read a 9,000-byte file in chunks across 4 KiB block boundaries, checked byte contents and EOF, loaded two copies of a packaged AEX program into separate address spaces and checked their data/BSS contents, rejected a checksum-damaged copy, then rejected a second image whose primary superblock was corrupted.

Useful serial logs and images are under the ignored `build/` directory. The fixed 128-sector payload is read as two 64-sector BIOS transfers. It reserves 4 KiB for stage 2 and 60 KiB for the embedded kernel; the current kernel binary is 36,936 bytes and its full memory span is 630,784 bytes.

## Files touched in this continuation

- `kernel/entry.S`, `kernel/linker.ld`: own GDT, linker-delimited BSS clear and full kernel memory span, TSS descriptor storage, kernel and double-fault stacks.
- `kernel/vm.c`, `kernel/vm.h`, `kernel/linker.ld`: NX enablement, RX/R-NX/RW-NX kernel sections, user execute policy, shared high kernel mappings, guarded owned regions, and VM self-tests.
- `kernel/heap.c`, `kernel/heap.h`: aligned kernel heap, region-backed growth/release, checked `calloc` and `free`, and runtime self-test.
- `kernel/interrupts.S`, `kernel/interrupts.h`, `kernel/user_test.S`, `kernel/task_test.S`, `kernel/syscall.h`, `kernel/task.c`, `kernel/task.h`: exception and syscall frames, CPL3 entry/return, ABI v1, cooperative task switching, bounded copied IPC, task teardown, and user-mode tests.
- `boot/boot.S`, `boot/stage2.S`, `kernel/kernel.c`, `kernel/memory.c`, `kernel/memory.h`, `kernel/pci.c`, `kernel/pci.h`: two-chunk BIOS payload read, bounded E820 collection, boot-info creation, shared allocator, and read-only PCI inventory.
- `scripts/build.sh`, `scripts/finalize-kernel-image.py` (BSS plus aligned data-span validation), `scripts/test-exceptions.sh`, `scripts/test-qemu.sh`, `scripts/test-uefi.sh`, `scripts/test-e820-truncation.sh`, `scripts/test-high-memory.sh`, `Makefile`, `tests/test_memory.c`: kernel build and full-BSS span assertion, revised BIOS payload layout, and host/firmware tests.
- `kernel/afs.c`, `kernel/afs.h`, `kernel/virtio_blk.c`, `kernel/kernel.c`: AFS v1 metadata mount validation and block-driver QEMU tests.
- `kernel/aex.c`, `kernel/aex.h`, `kernel/task.c`, `tools/aex.py`, `tests/test_aex.py`, `tests/test_aex_kernel.c`, `tests/aex_smoke.S`: AEX v1 format validation and bounded loading into isolated ring-3 tasks.
- `tools/afs.py`, `tests/test_afs.py`, `scripts/test-afs-mount.sh`, `Makefile`, `.gitignore`: host image tools, corruption tests, and QEMU mount acceptance.
- `README.md`, `docs/AFS_V1.md`, `docs/ARCHITECTURE.md`, `docs/DEVELOPMENT.md`, `docs/ROADMAP.md`, `docs/STATUS.md`: current format, guarantees, acceptance evidence, and limits.

## Known limits and next work

- Only `#UD`, `#DE`, `#PF`, and `#DF` paths were exercised; other exception vectors remain untested.
- OVMF `#PF`/`#DF` now report through the kernel handlers and the double-fault IST after the kernel switches to its own page tables. Other exception vectors and recovery behavior remain untested.
- No IDT gates above vector 31, PIC/APIC setup, timer, ACPI parsing, or external IRQ delivery yet.
- No physical AMD hardware test, task-creation syscall, kernel filesystem writes, network stack, graphics stack, shell, or desktop exists yet. AEX support is a bounded kernel API that reads from AFS; it has no arguments, runtime, dynamic linking, or user-facing process manager.
- NX is a boot requirement: CPUs without the CPUID NX bit are rejected. The allocator and VM manager are single-CPU and unsynchronized. Physical memory management stops at 4 GiB, while the kernel identity map covers 0–4 GiB. User regions and the kernel high arena are each bounded to 16 entries; the kernel arena covers 64 MiB and also backs the heap. Kernel regions support read-only or read/write and remain NX; there is no general kernel executable allocator. `int 0x80` implements ABI v1 for the built-in test and task pair. The scheduler is cooperative, single-CPU, and invoked by yield/exit; IPC is a copied, one-slot mailbox capped at 64 bytes. Handles are supplied to the built-in pair and checked against each task’s peer capability. AEX loading and kernel-side task slots exist, but there is no task-creation syscall, blocking IPC, or timer preemption. BIOS collection caps at 64 entries and disables the allocator if truncated.
- The BIOS image reserves 60 KiB for the embedded kernel; the current kernel binary is 36,936 bytes.
- VirtIO coverage is limited to the QEMU transitional/legacy PCI interface, one queue, synchronous sector I/O, and the tested QEMU backend. Modern transport, interrupts, multi-queue operation, error recovery under device reset, filesystem writes, and physical storage remain untested.
- Next: add kernel-side AFS file writes with allocation updates and crash-consistency checks; then define a task-creation syscall only after handle, quota, and cleanup semantics are tested. Add timer-driven preemption only after a complete IRQ/controller path exists. Keep external interrupts masked until then.

## Repository

Source is tracked at [github.com/root465-lipcripto/AETHER-OS](https://github.com/root465-lipcripto/AETHER-OS). The repository is private while development continues; no installable release or physical AMD validation is claimed.
