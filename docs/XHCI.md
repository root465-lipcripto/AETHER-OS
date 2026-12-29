# xHCI discovery and root-port status

AETHER detects a PCI xHCI host controller, validates its capability-register
layout and reads the root-port status registers. It does not initialize the
controller or enumerate USB devices.

The probe matches PCI class `0c:03:30`, sizes BAR0 while I/O and memory decode
are disabled, restores the original BAR and command register, enables memory
decode, and maps the controller range through the kernel MMIO mapper. It does
not enable PCI bus mastering, reset the xHC, allocate DMA rings, or ring a
doorbell. Capability registers are read as aligned 32-bit accesses. The parser
checks the version, operational-register extent, interrupter and port counts,
runtime-register extent, doorbell-array extent for every reported slot, the
entire root-port register array, and all regions against the BAR length. Once
the controller is found, startup reads each Port Status and Control register
using aligned 32-bit accesses. It reports connected ports, enable state, link
speed code and overcurrent state. This is a snapshot only: it does not write
PortSC change bits, reset a port, enable bus mastering, or start DMA.

`make xhci-test` covers valid layouts, truncated BARs, invalid versions,
misaligned offsets, overlapping regions, out-of-range doorbells, port bounds
and status decoding. The BIOS/UEFI `make xhci-qemu-test` target attaches QEMU's
`qemu-xhci`, `usb-kbd` and `usb-mouse` models and requires at least one root
port to report a connection. The UEFI case places the BAR above 4 GiB. This
proves MMIO discovery and a read-only root-port snapshot, not HID enumeration,
keyboard or pointer input.

The next driver stage must perform controller ownership and reset safely,
allocate bounded DMA-visible command and event rings, observe port changes,
enumerate devices and descriptors, configure interrupt-IN endpoints for HID,
and route validated reports into the existing kernel input queues. Each stage
needs malformed-completion, timeout and controller-reset coverage before the
following stage is enabled.

References: [Intel xHCI specification 1.2](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf),
[QEMU USB emulation](https://www.qemu.org/docs/master/system/devices/usb.html).
