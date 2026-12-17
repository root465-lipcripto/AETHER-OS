# ACPI hardware discovery

The UEFI loader selects the ACPI 2.0 configuration-table GUID when present,
falling back to the ACPI 1.0 GUID. Boot-info v3 passes the physical RSDP
address to the kernel. BIOS searches the first KiB of the EBDA and the
0xe0000–0xfffff legacy area on 16-byte boundaries.

The parser checks RSDP checksums, selects XSDT when supplied, and validates
the root and MADT table lengths and checksums. It records local APIC and
x2APIC processor entries, I/O APIC addresses and GSI bases, interrupt source
overrides, and a local APIC address override. Processor flags are retained
with each entry. Unknown MADT entry types are skipped using their declared
length. A malformed entry or an exceeded bound rejects the topology.

Limits are 64 processor entries, 8 I/O APICs, 24 interrupt overrides, 256 root
entries, and 64 KiB per system description table. The physical reader is
restricted to the current 4 GiB direct map. UEFI table reads require ACPI
reclaim or NVS descriptors. BIOS reads also accept E820 reserved ranges
for firmware-provided pointers, as needed by SeaBIOS. BIOS discovery reads
only the specified low-memory search areas and the EBDA pointer. Firmware
tables are never modified by the parser.

The discovered topology is available through `aether_acpi_topology()` after
successful initialization. Discovery itself does not program an interrupt controller. The bootstrap CPU
can use the [local APIC timer](LAPIC.md) after discovery. AML interpretation,
[I/O APIC routing](IOAPIC.md) uses the discovered interrupt overrides. SMP startup remains future work.

## Verification

`make acpi-test` exercises synthetic ACPI 1.0 and newer roots, MADT entries,
checksums, malformed lengths and out-of-range addresses. `make acpi-qemu-test`
boots BIOS and UEFI with four virtual CPUs and verifies the discovered
processor and interrupt-controller counts. Set the usual `AETHER_QEMU` and
OVMF environment variables for local firmware paths. Physical AMD hardware
remains untested.

The format follows the [ACPI specification](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html)
and the [UEFI system table specification](https://uefi.org/specs/UEFI/2.11/04_EFI_System_Table.html).
