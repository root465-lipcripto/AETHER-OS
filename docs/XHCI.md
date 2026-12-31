# xHCI controller foundation

AETHER initializes a PCI xHCI controller with bounded controller rings and
enumerates connected root-port devices into independent slots. For each
device, it reads Device and Configuration Descriptors through Endpoint 0 and
identifies a boot keyboard or mouse interrupt-IN endpoint. For high-speed and
SuperSpeed HID endpoints with a valid interval, it configures the xHCI
endpoint, sends `SET_CONFIGURATION`, and selects the HID boot protocol. BIOS
QEMU verifies simultaneous keyboard and mouse report delivery with the legacy
i8042 controller disabled. Physical AMD USB controllers remain unverified.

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
kernel uses synchronous `Enable Slot`, boot-time `Disable Slot`, and
`Address Device` commands. At runtime, a disconnected device's `Disable Slot`
is posted asynchronously and matched by command TRB address and slot ID. A
successful completion clears its DCBAA entry before reclaiming device DMA;
failed completion leaves DMA allocated. Non-command events observed during a
command wait are retained in a bounded software queue for later polling.

For each connected root port, the kernel clears stale RW1C status changes,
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
size, and polling interval. For high-speed or SuperSpeed endpoints with
`bInterval` from 1 through 16, the driver adds the endpoint context with DCI
`2 * endpoint number + 1`, submits `Configure Endpoint`, then sends
`SET_CONFIGURATION` and HID `SET_PROTOCOL(boot)` over Endpoint 0. The current
Each device keeps an Endpoint 0 ring and, when it has a supported boot HID
interface, an independent HID ring and report buffer. The driver posts one
interrupt-IN TRB and re-arms it after successful or short-packet completion.
The timer polls the shared event ring without blocking, demultiplexes reports
by slot and TRB address, and hands keyboard or mouse reports to the existing
foreground input queues. Host tests cover keyboard translation and mouse
movement, button transitions, ownership and bounded queue capacity.
The dedicated BIOS QEMU test disables i8042, injects a key down and key up
through QMP, observes two successful xHCI Transfer Events, and confirms that
the key reached the guest input queue. Other speed/interval combinations
remain unsupported.

## Current limits

- Connected devices are enumerated into independent xHCI slot state during
  boot. Root-port disconnection is detected by the timer poller, HID reports
  stop being re-armed for the disconnected slot, and the kernel reports the
  port and slot. The driver submits `Disable Slot` asynchronously and releases
  the slot's six DMA pages only after a successful command completion. Hotplug
  reset, `Enable Slot`, and `Address Device` are timer-driven and complete
  asynchronously. Endpoint 0 then fetches Device and Configuration Descriptors;
  a supported boot HID endpoint is configured with `Configure Endpoint`,
  `SET_CONFIGURATION`, and `SET_PROTOCOL(boot)`. Control-transfer completions
  stay in the event queue until the enumerator consumes them. BIOS and UEFI
  QEMU verify a QMP-added replacement mouse at both high and full speed reaches
  HID-ready state and delivers input after configuration.
- Only the first boot HID interface on each device is configured. Full-/low-
  speed interrupt intervals are translated from 1 ms units to the xHCI
  power-of-two microframe field; high-/SuperSpeed intervals 1 through 16 map
  directly to exponents 0 through 15. Runtime reports are verified for
  full-speed keyboard and mouse devices and a high-speed mouse; low-speed and
  SuperSpeed runtime HID still need QEMU coverage.
- USB keyboard and mouse delivery, including hotplug, is verified in QEMU only.
  BIOS and UEFI cover full-speed keyboard/mouse delivery and multi-device
  hotplug. Physical AMD USB controllers, low-/SuperSpeed devices, and alternate
  HID protocols remain untested.
- Multi-device keyboard and mouse delivery has BIOS and UEFI QEMU evidence.
  Simultaneous devices of the same type remain untested.
- The primary xHCI interrupter uses one MSI-X entry routed to the BSP xAPIC
  after the IDT and local APIC are ready. The top half drains event TRBs into a
  bounded 512-entry queue; the timer path retains responsibility for HID input
  delivery and hotplug state transitions. If MSI-X setup is unavailable, the
  timer path reads the event ring directly. QEMU keyboard and mouse tests
  require both MSI-X activation and an observed interrupt. This is an
  interrupt-assisted event path with timer-driven bottom-half processing.
- The QEMU test does not establish support for physical AMD USB controllers.
- The QEMU xHCI model does not prove a BIOS/OS semaphore contention case; the
  ownership code is exercised only when that extended capability is present.

## Verification

`make xhci-qemu-test` boots BIOS and UEFI/OVMF QEMU with a `qemu-xhci`,
`usb-kbd`, and `usb-mouse`. It checks the controller's PCI identity and BAR,
the initialized DMA-ring marker, two connected root ports, successful root
port reset, Address Device and Configure Endpoint completions, Endpoint 0
Device and Configuration Descriptor transfers, `SET_CONFIGURATION`, and HID
`SET_PROTOCOL(boot)` for the parsed keyboard endpoint.
The current QEMU result is port 5, slot 2, speed 3, descriptor `0627:0001`,
and HID endpoint `0x81` with an 8-byte packet and interval 7 under both
firmware paths. Host tests cover capability bounds, root-port status, HID
descriptor bounds, endpoint validation and boot-keyboard report translation.
This verifies endpoint setup in QEMU, not report delivery or physical AMD USB
controller compatibility. `make xhci-hid-qemu-test` separately boots the GPT
system disk in BIOS QEMU with `pc,i8042=off` and `qemu-xhci` plus `usb-kbd`.
It presses and releases `a` through QMP, requires successful transfer events
for both reports, checks that the kernel delivered a keyboard input event, and
requires the MSI-X enable and handled-event markers. The test proves this path
in the QEMU model only. `make xhci-mouse-qemu-test`
uses `usb-mouse`, waits for the desktop compositor, and verifies relative X/Y
motion plus left-button state through the same foreground input queue. Both
keyboard and mouse tests passed in BIOS QEMU;
`make xhci-full-speed-mouse-qemu-test` and
`make xhci-full-speed-mouse-uefi-qemu-test` additionally bind a USB 1.1
full-speed mouse, check speed ID 1 and descriptor `bInterval=10`, and verify a
relative-motion/button report reaches the input queue. The BIOS
`make xhci-full-speed-keyboard-qemu-test` and
`make xhci-full-speed-keyboard-uefi-qemu-test` check a full-speed boot keyboard
and keydown/keyup reports under BIOS and UEFI. Host tests exhaustively check
full-speed intervals from 1 through 255 ms, low-speed intervals in the USB-valid
range from 10 through 255 ms, and high-/SuperSpeed intervals from 1 through 16.
Invalid low-speed values below 10, invalid speed, zero and out-of-range values
are rejected. This proves the interval-field encoder across valid and invalid
input domains; it does not provide runtime coverage for every encoded field.
The pure endpoint-parameter validator also checks IN direction, reserved
address bits, nonzero endpoint number, boot-report packet minimums, and the
speed-specific packet maximum (8 bytes low speed, 64 full speed, and 1024
high/SuperSpeed), then returns the DCI and encoded interval used for the input
context. Host tests cover these speed boundaries and reject invalid endpoint
addresses. The local QEMU 11.1.4-1.fc45 `usb-kbd` and `usb-mouse` models
expose `usb_version` but no speed-selection property. `usb_version=1`
enumerates as full-speed (speed ID 1); the BIOS keyboard and mouse runtime
tests passed with that setting. The keyboard model rejects `usb_version=0`
and `usb_version=3` before enumeration with `Invalid usb version 0 for usb
hid device` and `Invalid usb version 3 for usb hid device`, respectively.
These checks confirm that the built-in HID models cannot produce low-speed or
SuperSpeed evidence; the suite therefore has no low-speed or SuperSpeed device
case. The endpoint parameter tests still validate speed ID 2 (low-speed) and
ID 4 (SuperSpeed), but that remains host-level evidence rather than
device-runtime validation.
`make xhci-multi-qemu-test` attaches both devices at once, requires separate
boot-HID endpoints and distinct slots, then verifies an MSI-X event plus
keyboard and mouse input through their respective queues. The multi-device test passes in BIOS and UEFI
QEMU. It then removes the mouse with QMP `device_del`, observes port 6 / slot
2 disconnect notification, and waits for successful asynchronous `Disable
Slot` completion and DMA reclamation. The command completion is matched by
both slot ID and command-ring TRB address. If the command fails, DMA remains
owned and allocated. After release, the test sends keyboard keydown and keyup
again and observes both transfer completions while i8042 remains disabled.
Deferred events for the retired slot are discarded before its state is reset.
The test then attaches a replacement mouse with QMP and observes the timer
poller complete root-port reset, `Enable Slot`, and `Address Device` at speed
3. It waits for asynchronous Device and Configuration Descriptor transfers,
`Configure Endpoint`, `SET_CONFIGURATION`, and `SET_PROTOCOL(boot)` to reach
the HID-ready marker for that returned slot ID. QMP then injects relative
motion and a button press and the test requires the matching mouse report to
reach the foreground input queue. Enumeration control completions are retained
by the shared event poller until the state machine consumes them. The BIOS and
UEFI multi-device tests both verify this hotplug path; low-/SuperSpeed runtime
coverage and physical AMD devices remain open. Encoder unit coverage is
exhaustive across all interval inputs; runtime reports still use only the
intervals supplied by the available QEMU HID models.
`make xhci-multi-full-speed-hotplug-qemu-test` and its UEFI variant repeat the
same removal/recovery sequence with `usb_version=1` on the replacement mouse.
Both require the root-port reset, returned slot, `Address Device`, descriptor
and configuration transfers, HID-ready event, and the injected relative-motion
and button report at speed ID 1. `make xhci-poll-fallback-qemu-test` builds a
PIC-only image and verifies keyboard input with MSI-X unavailable; the test
requires the polling-fallback marker and confirms a QMP key report is delivered
through the PIC timer path.

High-speed runtime coverage also has dedicated UEFI targets:
`make xhci-high-speed-keyboard-uefi-qemu-test` requires a speed-ID 3 boot
keyboard, its `bInterval=7` endpoint and delivered keydown/keyup reports;
`make xhci-high-speed-mouse-uefi-qemu-test` requires a speed-ID 3 boot mouse,
its `bInterval=7` endpoint and delivered relative-motion/button state. These
pin high-speed runtime coverage to both firmware paths. QEMU's built-in HID
models do not expose low-speed or SuperSpeed devices, so those speeds still
need suitable device emulation or authorized physical-hardware testing.

## Specification references

- [Intel xHCI specification, controller initialization and USB device
  enumeration](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf)
- [USB-IF HID 1.11 class specification](https://www.usb.org/sites/default/files/documents/hid1_11.pdf)
- [Linux xHCI register definitions](https://github.com/torvalds/linux/blob/master/drivers/usb/host/xhci.h)
- [QEMU USB device emulation](https://www.qemu.org/docs/master/system/devices/usb.html)
