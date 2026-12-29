# xHCI controller foundation

AETHER initializes a PCI xHCI controller with bounded DMA rings, addresses one
connected device, reads its Device and Configuration Descriptors through
Endpoint 0, and identifies a boot keyboard or mouse interrupt-IN endpoint.
When USB Legacy Support is advertised, the kernel requests the OS-owned
semaphore and waits for BIOS ownership to clear. It does not yet configure the
interface or consume HID reports.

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
kernel supports serial `Enable Slot`, `Disable Slot`, and `Address Device`
commands. Non-command events observed during a command wait are retained in a
bounded software queue for later polling.

For one connected root port, the kernel clears stale RW1C status changes,
issues a USB port reset, and polls for reset completion and an enabled port.
It allocates an Output Device Context, Input Context, and Endpoint 0 Transfer
Ring, using the context size reported by HCCPARAMS1. The Input Slot Context
identifies the device speed and root port; the control Endpoint 0 Context uses
the speed-specific initial packet size and a producer cycle state of one.
`Address Device` installs the context and asks the xHC to assign the USB
address. The driver then posts three-TRB GET_DESCRIPTOR control transfers
(Setup, Data, Status) through Endpoint 0. It reads eight bytes initially for
full-speed devices and requests the full 18-byte Device Descriptor for low-,
high-, and SuperSpeed devices. It requests the bounded Configuration Descriptor into
a second position on the same transfer ring and parses the descriptor stream
to find the first alternate-setting-zero HID boot keyboard or mouse with an
interrupt-IN endpoint. This descriptor scan validates every record length,
the total descriptor extent, endpoint direction and transfer type, packet
size, and polling interval. The addressed slot and DMA structures remain
allocated; the driver does not issue `SET_CONFIGURATION` or `SET_PROTOCOL`,
configure interrupt endpoints, or consume input reports.

## Current limits

- Only one connected device is addressed. Multi-device slot tracking and
  disconnect/re-enumeration lifecycle are not implemented.
- Endpoint 0 is the only configured endpoint. The driver identifies a boot
  HID interrupt-IN endpoint but does not issue `SET_CONFIGURATION` or
  `SET_PROTOCOL`, fetch HID report descriptors, arm interrupt transfers, or
  parse reports.
- Keyboard and mouse input still comes from the existing PS/2 path or COM1.
- xHCI interrupts are not enabled; event-ring polling is the current mode.
- The QEMU test does not establish support for physical AMD USB controllers.
- The QEMU xHCI model does not prove a BIOS/OS semaphore contention case; the
  ownership code is exercised only when that extended capability is present.

## Verification

`make xhci-qemu-test` boots BIOS and UEFI/OVMF QEMU with a `qemu-xhci`,
`usb-kbd`, and `usb-mouse`. It checks the controller's PCI identity and BAR,
the initialized DMA-ring marker, two connected root ports, successful root
port reset, Address Device completion, Endpoint 0 Device and Configuration
Descriptor transfers, and a parsed HID boot-keyboard interrupt-IN endpoint.
The current QEMU result is port 5, slot 2, speed 3, descriptor `0627:0001`,
and HID endpoint `0x81` with an 8-byte packet and interval 7 under both
firmware paths. Host tests cover capability bounds, root-port status, HID
descriptor bounds and endpoint validation. This verifies HID interface
discovery in QEMU, not configured report delivery or physical AMD USB
controller compatibility.

## Specification references

- [Intel xHCI specification, controller initialization and USB device
  enumeration](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf)
- [USB-IF HID 1.11 class specification](https://www.usb.org/sites/default/files/documents/hid1_11.pdf)
- [Linux xHCI register definitions](https://github.com/torvalds/linux/blob/master/drivers/usb/host/xhci.h)
- [QEMU USB device emulation](https://www.qemu.org/docs/master/system/devices/usb.html)
