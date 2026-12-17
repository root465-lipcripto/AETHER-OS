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

During a normal user session, secondary CPUs enter the scheduler and can run
ready user tasks. Each CPU tracks its current task and idle frame separately.
Local timer interrupts preempt user tasks. The bootstrap CPU continues to own
device interrupts and the session lifecycle. At the end of the session, APs
return to their startup workers. The boot self-tests and the deterministic
blocking-input test retain bootstrap-only scheduling.

Kernel dispatch is serialized by a global spin lock. Interrupt gates keep
interrupts disabled while the lock is held. The return path switches to the
selected kernel stack before releasing the lock, preventing another CPU from
reusing a stack that is still in use. Each CPU has its own TSS kernel-stack
pointer. A user-mode fault retires the affected scheduled task.

On entry to the locked kernel path, the CPU reloads CR3. Shared page-table
changes also issue a synchronous xAPIC invalidation request to every online
CPU. Each CPU reloads CR3 and acknowledges the request before the caller may
reclaim page tables or frames. A CPU waiting for the kernel lock checks for
pending requests while spinning. The dedicated interrupt handler can service
requests without acquiring that lock. A failed delivery or missing
acknowledgement halts the requesting CPU rather than allowing unsafe reuse.

The kernel disables global translations and PCIDs when installing its page
tables. It tracks each CPU's active user root and refuses to destroy a root
still in use. The VM layer invalidates active user mappings when changed.
New AEX programs start with a private address space. Threads created inside a program share that address space. See [User threads](THREADS.md).
Kernel execution remains serialized, and AP timers use the BSP's calibration.
x2APIC IDs above 254 and CPU hotplug are unsupported. Physical hardware remains
unverified.

If startup fails or times out, the kernel retains the AP stack and startup
configuration and does not start additional CPUs. This allows a late AP to
read its original configuration safely. The serial summary reports the
number of verified processors and failures.

## Verification

`make smp-qemu-test` builds both firmware images and boots QEMU with 1, 2, 4,
and 8 virtual CPUs under BIOS and UEFI. It checks the observed APIC IDs,
distinct stacks, shared page-table root, IST stack bounds, and at least two
local timer interrupts per AP and matching checksums from the parallel work.
The four-CPU runs also boot an AFS session and verify that CPU-bound user tasks
are assigned concurrently and enter the kernel from at least two distinct CPUs.
The serial summary reports the peak number of running tasks and a bit mask of
CPUs observed executing user code. Additional fixtures verify user fault
isolation and termination of a child running on another CPU. A termination
request is applied when that task next enters the kernel. `make smp-desktop-test` exercises the desktop
with four virtual CPUs under UEFI, including hover, launches and saved settings.
QEMU's CPU model can be selected with `AETHER_QEMU_CPU`.

`make tlb-qemu-test` builds a separate test image and verifies remapping with
2, 4 and 8 CPUs under BIOS and UEFI. Each CPU first reads the old mapping,
then reads the replacement without a probe-side flush. The test checks actual
flush acknowledgements for shared kernel mappings and for a user root loaded
on every CPU. It also checks that an active root cannot be destroyed.

Architecture reference for the processor modes and multiprocessor mechanisms
is the [AMD64 Architecture Programmer's Manual, Volume 2](https://docs.amd.com/v/u/en-US/24593_3.44_APM_Vol2).
