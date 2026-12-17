# Local APIC timer

AETHER uses the bootstrap processor's xAPIC timer as its preferred
periodic scheduling clock. The driver checks CPUID support and the APIC base
MSR against the ACPI MADT address. It requires xAPIC mode and an address in
the current 4 GiB direct map. When PAT is present, the selected page attribute
must be uncacheable. The identity page is marked with PCD and PWT before
the driver accesses its registers.

The timer runs with a divide factor of 16. Three bounded measurements against
PIT channel 2 provide a median estimate for the 100 Hz target. At least two
samples must agree within 25 percent. The driver checks that the periodic
counter advances before masking PIC IRQ0. Vector 48 acknowledges the local
APIC; the spurious vector 255 returns without an EOI. Keyboard, mouse and
COM1 use [I/O APIC routing](IOAPIC.md) when available, with PIC fallback.

If discovery, capability checks or calibration fail, the kernel retains the
PIT channel 0 and PIC timer path. Build with `AETHER_FORCE_PIC=1` to select
that path explicitly. Legacy fallback depends on firmware providing usable
PIC interrupt routing. The calibration temporarily uses PIT channel 2 and
restores port 0x61 afterward.

`make lapic-qemu-test` checks CPU-bound preemption with LAPIC and forced
PIC fallback under BIOS and UEFI. It also checks BIOS with the APIC CPUID
feature masked. The test builds its forced-PIC image separately. OVMF may
require an APIC for its own startup, so its fallback test leaves the virtual
APIC available to firmware. The host suite and UEFI compositor test cover
other scheduler and input paths.

The bootstrap CPU calibrates the timer. [Secondary processors](SMP.md) use the
same count for their local timers and receive INIT and STARTUP IPIs.
Independent AP timer calibration and x2APIC support remain open.
Physical AMD timer accuracy and interrupt routing remain unverified.
The register model follows the [AMD64 system programming manual](https://docs.amd.com/v/u/en-US/24593_3.44_APM_Vol2).
