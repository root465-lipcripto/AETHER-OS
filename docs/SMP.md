# Secondary processor startup

AETHER starts enabled ACPI MADT processors using xAPIC INIT and STARTUP
interprocessor interrupts. The bootstrap processor sends each target an INIT,
waits 10 ms, then sends two STARTUP IPIs separated by 200 µs. Startup is
sequential so the two-page bootstrap area can carry one configuration at a time.

UEFI reserves two contiguous pages below 1 MiB before ExitBootServices and
passes their address in boot-info v4. BIOS selects two pages from an explicitly
usable E820 range between 0x80000 and 0x90000, rejecting overlaps with reserved
ranges. The physical allocator reserves the first 2 MiB. The first page contains
the real-mode trampoline and its GDT, then becomes supervisor read-only and
executable. The second page holds the startup configuration and remains NX.
Failure to obtain this area leaves the bootstrap processor running alone.

Each AP enters long mode with the kernel page-table root, a private 16 KiB
kernel stack, a separate 16 KiB interrupt-stack table (IST) stack, a private
GDT and TSS, and a per-CPU GS base. A software interrupt verifies that IST1
uses the separate stack. Each AP then enables its local xAPIC timer and
acknowledges startup after two timer interrupts. The timer uses the bootstrap
CPU's calibrated count. The shared AP IDT handles timer and spurious
interrupts and halts on unexpected exceptions.

After startup, a bounded per-CPU mailbox runs kernel work outside interrupt
context. The startup check divides the read-only kernel text among the APs,
computes a checksum on each, and compares the results on the bootstrap CPU.
Release/acquire operations publish the work and its result. A local timer
wakes an idle AP to check its mailbox.

The secondary CPUs otherwise remain in a kernel idle loop with interrupts
enabled. User tasks and device interrupts still run on the bootstrap CPU.
The scheduler, memory allocator, device drivers and system calls are not
concurrent yet. Per-CPU scheduling, locking, TLB shootdowns, per-CPU fault
diagnostics, and independently calibrated timers remain necessary before
running user tasks on APs. x2APIC IDs above 254, CPU hotplug and physical
hardware are unsupported or unverified.

If startup fails or times out, the kernel retains the AP stack and startup
configuration and does not start additional CPUs. This allows a late AP to
read its original configuration safely. The serial summary reports the
number of verified processors and failures.

## Verification

`make smp-qemu-test` builds both firmware images and boots QEMU with 1, 2, 4,
and 8 virtual CPUs under BIOS and UEFI. It checks the observed APIC IDs,
distinct stacks, shared page-table root, IST stack bounds, and at least two
local timer interrupts per AP and matching checksums from the parallel work.
The four-CPU runs also boot an AFS session and
verify that the bootstrap CPU preempts CPU-bound user tasks while AP timers
are active. QEMU's CPU model can be selected with `AETHER_QEMU_CPU`.

Architecture reference for the processor modes and multiprocessor mechanisms
is the [AMD64 Architecture Programmer's Manual, Volume 2](https://docs.amd.com/v/u/en-US/24593_3.44_APM_Vol2).
