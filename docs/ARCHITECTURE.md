# Architecture notes

## Current boot chain

```text
BIOS firmware
  -> 512-byte AetherBoot stage 1 (LBA 0)
  -> fixed 128-sector payload (LBAs 1–128, loaded at 0x8000)
       -> stage-2 code at payload offset 0 (physical 0x8000)
       -> flat kernel at payload offset 3584 (physical 0x8e00)
  -> 32-bit protected mode
  -> 64-bit long mode with a temporary 0–1 GiB identity map
  -> kernel entry at 0x100000
```

The first stage loads the 128-sector payload with two 64-sector BIOS EDD requests, keeping each transfer within a 32 KiB chunk. Stage 2 checks the versioned kernel image header, exact file and memory bounds, FNV-1a corruption hash, and CPUID long-mode, PAE, and 2 MiB-page support; it collects up to 64 E820 records and copies the flat kernel to 1 MiB. The fixed payload reserves 4 KiB for stage-2 code and 60 KiB for the embedded kernel. The page tables are now replaced by kernel-owned tables that retain the initial identity map. This BIOS path was observed booting in QEMU with its `qemu64` profile; physical hardware is untested.

## CPU descriptor and exception foundation

At kernel entry, AETHER installs its own flat GDT (null, 64-bit code, data, and 64-bit TSS descriptor) and reloads CS before loading the data selectors. The TSS supplies `RSP0` and a 16 KiB dedicated interrupt-stack-table (IST) stack for vector 8 (double fault). A 256-entry IDT is allocated with gates installed for CPU exceptions 0–31, PIT IRQ0 at vector 32, and COM1 receive IRQ4 at vector 36. During the normal AFS user session, the 8259 PIC is remapped, the PIT is programmed at 100 Hz, and UART input is buffered by its interrupt handler; other PIC IRQs remain masked. The timer rotates runnable ring-3 tasks. BIOS QEMU covers timer scheduling and UART input; physical AMD interrupt stability remains unverified.

The kernel entry clears the complete linker-defined BSS range before selecting its own stack or calling C code. This makes BIOS and UEFI startup consistent even though only the UEFI loader currently zero-fills the kernel allocation. The freestanding kernel is compiled with `-mgeneral-regs-only` until AETHER defines and initializes per-CPU FPU/SIMD state management.

The shared assembly stubs normalize error-code and no-error-code exceptions, save all general-purpose registers, and pass a frame to a serial diagnostic panic handler. The diagnostic reports RIP, CS, RFLAGS, all saved GPRs, and CR2 for page faults. `make exception-test` uses separate kernel images and triggers `#UD`, `#DE`, general `#PF`, read-only 4 KiB write faults, and `#DF` on both SeaBIOS and OVMF. The double-fault report confirms the frame is on the dedicated IST stack for both firmware paths. These checks pass after the kernel installs its own identity map through 4 GiB; exception handling still halts after reporting instead of recovering. `make preemption-test` separately verifies PIT delivery by requiring a CPU-bound child to finish before its parent and then confirms the parent can reap that already-exited child. Physical AMD hardware is not validated.

## UEFI boot chain

```text
UEFI firmware
  -> EFI/BOOT/BOOTX64.EFI (AetherBoot PE32+ application)
  -> locate LoadedImage and SimpleFileSystem protocols
  -> read AETHER/KERNEL.BIN from the FAT32 EFI System Partition
  -> allocate kernel pages and a versioned boot-information page
  -> capture the UEFI memory map and call ExitBootServices
  -> jump to the position-independent x86-64 kernel
```

The loader validates the same image header and corruption hash before allocating the kernel. The linker-derived memory span includes the complete BSS (925,696 bytes in the current build), so UEFI allocates and reserves the bitmap allocator, page tables, and device-driver state as part of the kernel image. It retains the map in loader-owned memory and passes its address, byte size, descriptor size/version, firmware type, and full kernel allocation details through `struct aether_boot_info`. The kernel validates the descriptor layout and builds a physical page allocator for conventional memory below 4 GiB. Loader-owned memory remains unavailable because its descriptors are not conventional; the kernel does not reclaim it. The first console still uses COM1 and VGA text memory, not UEFI GOP. QEMU/OVMF smoke-tested this handoff, allocation above 1 GiB in a 2 GiB guest, and rejection of empty, truncated, and altered images; hardware remains untested.

The kernel heap allocates 16-byte-aligned blocks from supervisor-only, NX kernel regions with guard pages. It uses first fit, splits blocks when the remainder can hold metadata and an aligned payload, and coalesces adjacent free blocks. When no block fits, it grows by a page-backed region sized for the request (at least four pages). Empty secondary regions are destroyed; one region remains available for reuse. `calloc` checks multiplication overflow and clears the requested bytes. The heap is single-CPU and unsynchronized; it is not safe for concurrent calls or interrupt handlers. Startup tests cover alignment, growth, region release, splitting/coalescing, zeroing, overflow, and invalid/double frees.

The allocator uses two bitmaps for page availability and active allocations. Firmware-specific readers normalize UEFI conventional descriptors and BIOS E820 records into a versioned AETHER region list. Usable ranges are released first and reserved firmware ranges are applied afterward, so reserved ranges win overlaps. It reserves the low 2 MiB and the kernel/boot metadata ranges, and exposes single-page allocation at or above a requested physical address plus free. Startup testing runs 32 rounds of 16 concurrent allocations, checks uniqueness/alignment, frees in reverse order, checks free-count restoration, and rejects invalid frees. With memory above 1 GiB, it also allocates and frees a high page. After the 4 GiB kernel map is active, newly allocated pages are zero-filled; a reuse test writes a pattern, frees, reallocates, and checks the entire page, including a high physical page when present. The managed physical range ends at 4 GiB. It is single-CPU and unsynchronized. BIOS collection is capped at 64 records; if the continuation token says records remain, the incomplete map is rejected and allocator initialization is disabled.

The first kernel-owned virtual-memory manager builds a new PML4/PDPT/page-directory tree using 2 MiB supervisor read/write identity mappings through 4 GiB, then loads its CR3 and sets CR0.WP. It can split those large mappings into 4 KiB entries, map and unmap supervisor pages, invalidate the affected TLB entry, and translate addresses within the supported range. Empty leaf tables are returned to the physical allocator; a full, contiguous 4 KiB table with uniform flags is coalesced back to a 2 MiB mapping and its table page is reclaimed. Startup checks restore and coalesce one test region, fully unmap another region, map a virtual address above 1 GiB to a high physical page when available, then remove the mapping. It can create additional PML4 roots that share the supervisor-only kernel mappings. Each address space tracks up to 16 non-overlapping user regions in a bounded virtual window (4 GiB–512 GiB). Regions allow read-only, read/write, or read-only executable policy; writable+executable mappings are rejected and mappings default to NX. Optional guard pages remain unmapped. Page mapping requires a matching reservation; teardown unmaps pages but preserves caller-owned data frames. Each root also shares a supervisor-only high kernel mapping. The kernel arena spans 64 MiB and supports up to 16 owned read-only or read/write NX regions, with an unmapped guard page on each side. Read-only regions also make their physical identity aliases read-only for their lifetime.

NX is enabled only when CPUID reports it, by setting EFER.NXE before loading page tables with NX bits. The static kernel image is split into read-only executable text, read-only NX rodata, and read/write NX data+BSS; CR0.WP enforces supervisor write protection. QEMU checks section flags, kernel region guards, access across CR3 switches, and release. Syscall ABI v1 provides version query, bounded serial input/output, cooperative yield, child wait and status, copied IPC, task exit, AEX task creation, and bounded AFS file read/write/list calls. The kernel returns non-reused task handles during a boot, limits each task to one live child, blocks a waiting parent until child exit, and reclaims child resources at exit. BIOS AFS QEMU checks parent/child IPC, create errors, ring-3 file operations, and persisted contents. Normal startup attempts to load and run `init.aex` from a mounted AFS disk; the initial shell supports help, version, root listing, file display, running an AEX child and waiting for it, and exit. A missing file or exited task returns to the kernel console path. COM1 input arrives through IRQ4 and is buffered; a serial line read blocks only its calling task, allowing other ready tasks to run. When no task is runnable, the kernel enters an interruptible idle loop; UART input wakes a blocked reader. PIT ticks preempt runnable ring-3 tasks; all user tasks share AFS authority. Other external interrupts remain masked. Physical memory above 4 GiB is unmanaged.

The kernel is linked at 1 MiB for the BIOS path, but its code and constant data use position-independent references, allowing the UEFI loader to place the image at the address returned by `AllocatePages`. The image header and FNV-1a layout are specified in [KERNEL_IMAGE_FORMAT.md](KERNEL_IMAGE_FORMAT.md). FNV-1a catches accidental damage but provides no authenticity guarantee. The kernel reads PCI configuration mechanism #1 and records up to 128 functions. A narrowly matched VirtIO block driver handles transitional/legacy PCI ID `1af4:1001`: it enables I/O and bus mastering only on that function, allocates a physically contiguous queue below 4 GiB, and performs synchronous one-sector 512-byte reads/writes plus negotiated `FLUSH`. `make virtio-blk-test` checks sector I/O, flush, and host-side persistence. The AFS v1 reader validates primary/backup superblocks, alternating redo headers, bitmap, inodes, directory entries, and extents from a VirtIO disk. Its copy-on-write journal supports root-file reads and create/replace writes from ring 3, capped at 64 KiB per syscall; writes are refused without flush support. BIOS QEMU checks ring-3 read-back and host-visible contents, replacement across boots, and prepared-record recovery. Nested directories, per-task filesystem permissions, and physical-disk validation are absent. Modern VirtIO capabilities, interrupts, multiple queues, and physical disks are not supported. The UEFI loader itself is a PE32+ EFI application assembled from freestanding C and GNU binutils; its build script repairs the ELF-to-COFF relative relocation mapping produced by the current host `objcopy`. This is a toolchain workaround and should be replaced if a well-tested native UEFI cross-toolchain becomes part of the build environment.

## Invariants for the first boot path

- Stage 1 must remain exactly 512 bytes and end in the `0xAA55` BIOS signature.
- The fixed payload occupies exactly 128 sectors after the boot sector and is read in two 64-sector EDD requests.
- Stage-2 code is limited to its first 4 KiB; the embedded kernel is limited to the remaining 60 KiB. The build checks that the embedded bytes match `kernel.bin`.
- Stage 2's temporary page tables identity-map the low 1 GiB with 2 MiB pages; the kernel replaces them with a 4 GiB map after validating its live structures fit in that range. Bootstrap code, data, stack, VGA memory, kernel, boot information, firmware map, and kernel-owned page tables must remain below 4 GiB.
- The boot drive number comes from firmware (`DL`) and stage 1 restores it before transferring control.
- Only CPUs reporting long mode, PAE, and 2 MiB page support may enter the current long-mode path.
- The UEFI loader must finish all console and protocol calls before the final memory-map capture; a change to the map invalidates the key passed to `ExitBootServices`.
- The kernel is freestanding: no host OS ABI, startup runtime, or hosted C library is linked.
- The kernel GDT, TSS, IDT, and dedicated double-fault IST stack live in kernel memory; CPU exception gates 0–31 are installed before the boot banner, and PIT IRQ0/COM1 IRQ4 use vectors 32/36 during normal AFS user sessions.
- PIT IRQ0 and COM1 receive IRQ4 are unmasked only during the normal AFS user session; other device IRQs stay masked until their controller setup and handlers are implemented.

## Planned boundaries

The eventual architecture is a small kernel plus user-space services connected through an AETHER-defined IPC and capability model. AEX v1 and the current syscall ABI are initial, tested interfaces; they remain subject to change before external applications depend on them. AFS extension rules, package format, and AetherNet APIs still need specifications and tests.
