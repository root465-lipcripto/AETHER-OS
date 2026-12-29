# xHCI controller foundation

AETHER now initializes and starts a PCI xHCI controller with a bounded DMA
layout. If USB Legacy Support is advertised, the kernel requests the OS-owned
semaphore and waits for BIOS ownership to clear. This is the first operational
stage of the USB input path; it does not yet enumerate USB devices or deliver
HID reports.

## PCI discovery and MMIO bounds

Discovery matches PCI class `0c:03:30`. BAR0 sizing temporarily disables PCI
I/O and memory decode, saves and restores the BAR and command value, then the
probe enables memory decoding and maps the validated BAR. Bus mastering stays
disabled until the DMA pages and controller state are ready. Capability
validation bounds the operational registers, runtime area, doorbell array for
all advertised slots, and the full root-port register array against BAR size.
Root-port status reads remain aligned 32-bit MMIO reads.

## Startup sequence

The kernel validates the capability, operational, runtime, doorbell, and root
port ranges before touching controller state. It prepares zeroed, page-aligned
DMA pages for the Device Context Base Address Array (DCBAA), command ring,
event ring, and Event Ring Segment Table (ERST). It allocates the controller's
advertised scratchpad buffers when needed. A command ring has 255 usable
entries and a Link TRB in entry 255. The event ring has 256 entries in one
segment.

If the controller advertises the USB Legacy Support extended capability, the
kernel requests the OS-owned semaphore with a byte write and waits up to a
bounded interval for BIOS ownership to clear. It waits for the controller to
be ready, stops a running controller and waits for HCHalted, then requests
HCRST and waits for reset completion and CNR to clear. It enables PCI memory
and bus mastering, writes the DCBAA and command-ring pointers, configures the
polling event ring and slot limit, then sets Run/Stop. If initialization fails
after DMA pointers are installed, the kernel halts the controller before
releasing those pages; pages remain reserved if the halt cannot be confirmed.

Event consumption is currently polling based. The bounded poll helper checks
the Event Ring Cycle bit, advances its one-segment dequeue pointer, toggles the
consumer cycle at wrap, and updates ERDP. The command ring is ready, but the
kernel currently supports serial `Enable Slot` and `Disable Slot` commands. A
boot-time command test enables one slot, checks the matching Command Completion
Event and disables that slot again. Non-command events observed during a
command wait are retained in a bounded software queue for later polling.

## Current limits

- Only Enable Slot and Disable Slot commands are implemented; no Address Device
  command is issued and no slot remains allocated after the boot-time check.
- USB2 port reset, endpoint setup, control transfers, and HID report parsing
  are not implemented.
- Keyboard and mouse input still comes from the existing PS/2 path or COM1.
- xHCI interrupts are not enabled; event-ring polling is the current mode.
- The QEMU test does not establish support for physical AMD USB controllers.
- The QEMU xHCI model does not prove a BIOS/OS semaphore contention case; the
  ownership code is exercised only when that extended capability is present.

## Verification

`make xhci-qemu-test` boots BIOS and UEFI/OVMF QEMU with a `qemu-xhci`,
`usb-kbd`, and `usb-mouse`. It checks the controller's PCI identity and BAR,
the initialized DMA-ring marker, and connected root ports. The host test covers
capability bounds and root-port status parsing. These checks confirm controller
startup only; they do not claim USB input delivery.

## Specification references

- [Intel xHCI specification, controller initialization and USB device
  enumeration](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf)
- [Linux xHCI register definitions](https://github.com/torvalds/linux/blob/master/drivers/usb/host/xhci.h)
- [QEMU USB device emulation](https://www.qemu.org/docs/master/system/devices/usb.html)
