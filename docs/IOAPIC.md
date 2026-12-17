# I/O APIC interrupt routing

When the local xAPIC timer is active, the kernel attempts to route the
legacy keyboard, COM1 and optional PS/2 mouse interrupts through the I/O APIC.
The ACPI MADT provides controller addresses, GSI bases and ISA overrides.
The destination is the bootstrap CPU's physical APIC ID. The existing
interrupt vectors remain 33, 36 and 44.

The driver checks controller IDs, version, pin counts and overlapping GSI
ranges. ISA polarity and trigger flags are decoded from MADT overrides.
Reserved flag values, duplicate routes, pending level interrupts and firmware
NMI/SMI/INIT routes on a requested pin prevent activation. The kernel masks
unused ordinary redirection entries and preserves firmware NMI/SMI/INIT
entries. It installs the selected routes while interrupts are disabled, then
masks the legacy PIC. Device handlers acknowledge through the local APIC.

The register table is saved before programming. If programming or readback
fails, modified entries are restored. A failed restoration stops the kernel
because the interrupt routing state is uncertain. If discovery or validation
fails before programming, the PIC remains in use. PIC fallback also remains
available in a build made with `AETHER_FORCE_PIC=1`. It requires firmware
legacy interrupt routing.

The current implementation requires xAPIC mode, a 4 GiB direct map, and
page-aligned I/O APIC addresses in the high MMIO aperture starting at
0xf0000000. It supports up to eight controllers and 120 pins per controller.
Indirect register accesses currently occur on the bootstrap CPU with
interrupts disabled. Allowing other CPUs to configure the I/O APIC will
require locking around those accesses.

## Verification

`make ioapic-test` uses a register model to test multiple controllers, ACPI
overrides, invalid routes, preserved NMI entries, and rollback after each
possible write failure. `make ioapic-qemu-test` checks routing selection and
preemption on BIOS and UEFI, serial input through the I/O APIC and PIC
fallback, and UEFI keyboard/mouse input through the compositor. The latter
uses QMP input and framebuffer pixel checks.

The register layout follows the [I/O APIC redirection table documentation](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/6-chipset-c200-chipset-datasheet.pdf)
and the [ACPI MADT specification](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html).
Physical AMD hardware, PCI interrupt routing, MSI/MSI-X and x2APIC remain
unverified or unimplemented. [Secondary processors](SMP.md) currently handle
their local timer interrupts only.
