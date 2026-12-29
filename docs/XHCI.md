# xHCI controller discovery

AETHER currently detects a PCI xHCI host controller and validates its
capability-register layout. It does not initialize the controller or enumerate
USB devices.

The probe matches PCI class `0c:03:30`, sizes BAR0 while I/O and memory decode
are disabled, restores the original BAR and command register, enables memory
decode, and maps the controller range through the kernel MMIO mapper. It does
not enable PCI bus mastering, reset the xHC, allocate DMA rings, or ring a
doorbell. Capability registers are read as aligned 32-bit accesses. The parser
checks the version, operational-register extent, interrupter and port counts,
runtime-register extent, doorbell-array extent for every reported slot, and
all regions against the BAR length.

`make xhci-test` covers valid layouts, truncated BARs, invalid versions,
misaligned offsets, overlapping regions, and out-of-range doorbells. The
BIOS/UEFI `make xhci-qemu-test` target attaches QEMU's `qemu-xhci`, `usb-kbd`
and `usb-mouse` models and verifies capability discovery. The UEFI case places
the BAR above 4 GiB; this tests MMIO mapping only, not keyboard or pointer
input.

The next driver stage must perform controller ownership and reset safely,
allocate bounded DMA-visible command and event rings, observe port changes,
enumerate devices and descriptors, configure interrupt-IN endpoints for HID,
and route validated reports into the existing kernel input queues. Each stage
needs malformed-completion, timeout and controller-reset coverage before the
following stage is enabled.

References: [Intel xHCI specification 1.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf),
[QEMU USB emulation](https://www.qemu.org/docs/master/system/devices/usb.html).
