# AETHER OS — session status

Date: 2027-01-01

## 2027-01-01 — System-control capability checks

Extended the desktop AFS test app to call `REBOOT` and `POWEROFF` as an
ordinary child alongside the existing denied system-process and memory
queries. Both calls must return `-EACCES`. The UEFI development-volume and
BIOS GPT desktop QEMU tests passed; their privileged terminal requested ACPI
S5 and reset, and QMP observed the guest enter shutdown with
`-no-shutdown`/`-no-reboot`. The syscall documentation records that
`SYSTEM_CONTROL` is only granted automatically to boot init and must be
explicitly delegated. Physical AMD power behavior remains open.

## 2027-01-01 — HDA PCM capture in QEMU

Extended the test-only HDA stream to a 32 KiB cyclic stereo buffer and made
the BIOS/UEFI QEMU harness capture its output through the WAV backend. Both
boots passed codec discovery, route and format readback, cyclic DMA traversal,
and bipolar PCM capture on both stereo channels. The HDA stream format reads
back as 48 kHz; QEMU records at 44.1 kHz. Its backend leaves RIFF length fields
unset, so the test
repairs those fields after orderly QMP shutdown before validating the samples.
This proves sample delivery to QEMU's emulated audio backend, not audible
playback or compatibility with the physical AMD controller. Interrupt-based
audio, a ring-3 API and a desktop audio service remain open.

## 2026-12-31 — HDA cyclic output DMA

Extended the test-only HDA stream from first-byte progress to a full cyclic
BDL pass. Both 512-byte entries request interrupt-on-completion, and the
driver now requires `LPIB` to reach the second half and wrap back into the
buffer before it stops the stream. `make hda-qemu-test` passed with BIOS and
UEFI using QEMU 11.1.4 and EPYC-v4, reporting the cyclic-DMA marker on both
boots. This checks repeated buffer traversal in QEMU; it does not prove PCM
contents reached a speaker. HDA interrupt delivery, audible output, a user
audio service and physical AMD audio remain open.

## 2026-12-31 — Live physical-memory snapshot and terminal `free`

Added syscall 68, `MEMORY_INFO`, which returns a bounded snapshot of the
kernel allocator's managed and free 4 KiB pages, pages above 1 GiB, and
normalized firmware-region count. The compositor/terminal capability used for
system process inspection also guards this snapshot; ordinary child programs
do not inherit it. AETHER Terminal now prints managed, allocated, free and
above-1-GiB free capacity in KiB with `free`. `make test` passed, and the UEFI
desktop QEMU session verified invalid-pointer rejection, a valid snapshot, and
denial to a child without `SYSTEM_TASKS` (the child returned zero only when
both system-info calls were denied). The figures cover the allocator's current
0–4 GiB managed range and do not represent memory above that range or
per-process working sets.

## 2026-12-31 — UEFI high-speed USB HID coverage

Added dedicated UEFI QEMU targets for high-speed xHCI boot-keyboard and
boot-mouse reports and included both in GitHub Actions. Each test asserts
root-port speed ID 3 and interval 7 before injecting input with i8042 disabled.
Both targets passed locally with the bundled QEMU 11.1.4 and EPYC-v4 CPU
profile: keydown/keyup reached the AETHER terminal, and relative motion plus
left-button state reached the foreground input queue. QEMU's built-in HID
models still cannot represent low-speed or SuperSpeed devices; those runtime
paths and physical AMD USB remain unverified. See [xHCI](XHCI.md).

## 2026-12-31 — Taskbar UTC date and time

Expanded the desktop taskbar clock to show `MM-DD HH:MM` in UTC. The
compositor reads month and day from the kernel's validated RTC snapshot and
refreshes the display alongside the minute; when the RTC reports no valid
date, the bar shows a dashed placeholder. The date is explicitly UTC because
user-configurable timezone conversion is not implemented. Host desktop tests
passed, and `scripts/test-desktop-image-qemu.py` passed from the UEFI
development volume with the desktop applications, taskbar, window controls,
and ACPI poweroff checks. This is QEMU evidence, not a physical AMD test.

## 2026-12-31 — Native browser multiline forms

Added bounded HTML `<textarea>` controls to AETHER Web: source text initializes
the value, the control renders a two-line viewport, Enter inserts a line break,
and Home/End plus vertical arrows move the cursor between lines. Backspace and
Delete share the existing bounded editing path. GET encoding normalizes LF to
CRLF before percent encoding. Host form tests cover layout hit targets, cursor
movement, edits, required values and query serialization. BIOS/UEFI QEMU HTTP
and HTTPS tests now type a two-line value and assert the exact request query.
This remains a bounded forms subset; POST and other textarea attributes are
not implemented. See [AETHER Web](BROWSER.md).

## 2026-12-31 — HDA test-stream DMA progress

Added a test-only output stream setup with a two-entry aligned BDL and a
generated stereo PCM buffer. The stream reset/run bit definitions are checked
against QEMU's HDA register behavior; the first attempt had them reversed,
which made the controller reset instead of run. The harness now requires
`LPIB` to advance in both BIOS and UEFI QEMU boots. `make hda-qemu-test` passed
with QEMU 11.1.4, EPYC-v4, and a null audio backend. A QEMU WAV backend attempt
produced a valid empty RIFF file even while `LPIB` advanced, so no audible
playback or PCM capture claim is made. Full cyclic-buffer completion and
physical AMD behavior remain open. See [HDA](HDA.md).

## 2026-12-31 — HDA route and output pin setup

After finding an output-capable pin and an upstream converter, the HDA probe
saves route connection indexes and programs/read-backs connection selectors
for widgets with more than one input. It then sets and reads back the pin's
output-enable bit. The BIOS/UEFI QEMU fixture passes route and pin setup, but
its route widgets each have a single connection, so multi-input selector
programming is not covered by QEMU. The output converter now confirms PCM,
16-bit, and 48 kHz support, sets 48 kHz/16-bit/stereo format `0x0011`, and
reads it back. Stream DMA remains unconfigured; audible playback is not
claimed.
See [HDA](HDA.md).

## 2026-12-31 — HDA output-path discovery

Added bounded short- and long-form connection-list parsing, including NID
range expansion, and output-capable pin discovery. A breadth-first walk now
finds an output converter reachable from a pin. Detailed QEMU widget records
corrected the widget-type mapping: Audio Output Converter is type 0 and Audio
Input Converter is type 1. BIOS and UEFI QEMU both find DAC node 2 to pin node
3 through two widgets. Route programming and PCM output remain open.
See [HDA](HDA.md).

## 2026-12-31 — HDA codec topology queries

Extended the HDA probe to enumerate bounded function-group and widget ranges,
and count output converters and pin complexes. Repeated polling commands now
advance a software RIRB cursor and acknowledge the response interrupt status;
QEMU's response threshold had stopped CORB processing after the first command.
BIOS and UEFI QEMU report one audio function group, four widgets, one output
converter and two pin complexes. The new run validates the same sequence under
both firmwares. Playback, capture and physical AMD hardware remain untested.
See [HDA](HDA.md).

## 2026-12-31 — HDA controller and codec discovery

Added a bounded first-stage HD Audio probe. It finds PCI class 04:03, validates
and maps BAR0, enables memory and bus mastering, resets the controller, checks
codec STATESTS, starts 256-entry CORB/RIRB DMA rings and reads codec 0's vendor
and device ID with `Get Parameter`. Normal boot logs a discovered codec and
continues when no supported HDA device is present.

`make hda-qemu-test` builds dedicated BIOS and UEFI test images and passed on
both QEMU firmware paths with `intel-hda` and `hda-duplex`; each reported codec
address 0 and ID `1af4:0022`. This verifies controller reset, DMA ring
operation and a codec response. PCM stream setup, playback/capture, the
development machine's AMD HD Audio controller and audible output remain open.
See [HDA](HDA.md).

## 2026-12-31 — GitHub Actions xHCI runtime matrix

The [AETHER OS checks run](https://github.com/root465-lipcripto/AETHER-OS/actions/runs/52903945066)
passed the complete host suite and the firmware job on Ubuntu 24.04. In
addition to desktop and GPT system-disk coverage, the job ran xHCI controller
discovery, boot keyboard and mouse input, full-speed keyboard and mouse input
under BIOS and UEFI, and simultaneous-device full-speed mouse hotplug under
both firmware paths, using QEMU's EPYC-v4 CPU profile. Low-/SuperSpeed runtime
HID and physical AMD hardware remain unverified.

## 2026-12-29 — GitHub Actions host and firmware regression

The first [AETHER OS checks run](https://github.com/root465-lipcripto/AETHER-OS/actions/runs/52641631609)
passed on GitHub's Ubuntu 24.04 runners. The host job completed `make test`;
the firmware job passed the desktop regression from the development volume
under OVMF, then GPT system-disk coverage under UEFI and BIOS. QEMU used the
EPYC-v4 CPU profile. These results verify the configured emulated paths and
the CI dependency setup; they do not establish physical AMD or USB hardware
compatibility.

## 2026-12-29 — System-wide process snapshot in UEFI desktop

The complete desktop regression passed under OVMF/QEMU and BIOS QEMU with an
isolated AFS fixture. It verified the capability-gated `ps` snapshot, denial
of the same operation from a child without `SYSTEM_TASKS`, terminal execution
and output, icon hover, app launches, taskbar and window controls, and terminal
ACPI poweroff. The BIOS run booted a disposable GPT system disk assembled from
the same fixture. No physical AMD run is claimed. The persistent
`build/AETHER-desktop.afs` image was not modified during these tests.

## 2026-12-29 — Low-speed xHCI QEMU boundary checked

Tried the local QEMU 11.1.3 built-in HID model with `usb_version=0` to obtain
the still-missing low-speed runtime case. QEMU rejects the device before boot
with `Invalid usb version 0 for usb hid device`; its accepted USB 1.1 keyboard
and mouse models enumerate full-speed. No low-speed firmware or HID report
behavior is claimed. Host tests continue to cover the USB-valid low-speed
interval range and endpoint parameter encoding. Physical USB validation remains
outside the current QEMU-only phase.

## 2026-12-29 — DHCPv4 XID fallback and ordered-list styles

The DHCPv4 service now checks the random syscall result when selecting the
next transaction ID. CPUs without RDRAND use a per-service fallback sequence,
so renew and rebind do not cycle through a constant zero value; the fallback
is explicitly a freshness mechanism, not an entropy source. `make dhcp4-test`
and `make dhcp4-qemu-test` passed, including conflict decline/reacquisition,
T1 renewal, and T2 Rebind under BIOS and UEFI. The QEMU run used the default
CPU model without RDRAND. The ordered-list renderer also now supports decimal,
alphabetic and Roman `type` markers in addition to `start`, `value` and
`reversed`; `make html-test` and `make browser-qemu-test` passed.

IPv4 UDP integration is bounded to DHCPv4 and the documented Ring 3 endpoint
API. It does not provide DNS/TCP/HTTP over IPv4. After the XID fallback change,
`make ipv4-udp-qemu-test dhcp4-qemu-test` passed under BIOS and UEFI with the
EPYC-v4 profile. The DHCPv4 matrix also passed under the default QEMU CPU
profile, which does not expose RDRAND.

## 2026-12-29 — AFS space accounting and terminal `df`

Added an `AFS_SPACE` syscall gated by a dedicated task right that returns total and free 4 KiB
blocks, plus the terminal `df` command. Host metadata-cache tests check the
snapshot before and after writes and deletions and after remount; the ring-3
AFS test checks the result layout and invalid-pointer rejection. `make afs-test`,
`make afs-mount-test`, `make terminal-test`, and `make desktop-image-qemu-test`
passed. The AFS mount test exercised BIOS QEMU; the complete desktop regression
passed under OVMF with the emulated EPYC-v4 profile. No physical AMD storage or
filesystem test has been performed.

## 2026-12-29 — Full host regression after storage changes

The complete `make test` target exited successfully after the AFS capacity,
task-right and Settings changes. Coverage included the BIOS image build,
launcher state, shell and arcade logic, AFS/AEX validation, desktop assets,
HTML/browser parsing, cryptography, CPU/ACPI/interrupt and USB HID logic,
network protocol units, GPT, framebuffer composition and user-memory handling.
These host tests complement the firmware-specific QEMU checks above; they do
not establish physical AMD hardware behavior.

## 2026-12-29 — Least-privilege storage panel in Settings

Added the global `AFS_SPACE` task right, separate from file reads. Settings
receives only this right plus its existing `desktop.cfg` file capability; the
terminal receives the additional space right while retaining its existing
AFS rights. Settings displays used/free 4 KiB blocks and can refresh the
snapshot with `r`. The desktop QEMU regression requires the Settings storage-ready marker so a
denied syscall or missing panel fails the launch check. `make afs-mount-test`
passed the named-read denial check in BIOS QEMU; `make user-session-test`,
`make afs-path-qemu-test` (BIOS and UEFI), `make aex-test`, and
`make desktop-image-qemu-test` passed. OVMF/EPYC-v4 verified the storage-ready
and refresh markers. Physical storage remains untested.

## 2026-12-29 — Ordered-list rendering in AETHER Web

The browser's bounded HTML layout renders decimal, alphabetic and Roman markers
for direct children of `<ol>`, and bullet markers for `<ul>`. Ordered lists
support signed `start`, per-item `value`, and `reversed`; out-of-range Roman
ordinals use decimal markers. Host layout tests cover these cases. The UEFI
browser QEMU regression covers navigation, history, forms, IPv6 DNS/HTTP,
redirect, rendering and window lifecycle.

## 2026-12-29 — Staged IPv4 UDP datagrams

Queued IPv4 UDP sockets can send and receive payloads up to 1232 bytes through
bounded staged IPC. The original 40-byte send operation remains available.
Four endpoint slots each hold one queued datagram to keep the network service
under the AEX data/BSS ceiling; the current network-service BSS is 255,384
bytes of 262,144 bytes. Host endpoint coverage assembles and reads a 1232-byte
datagram, and the QEMU peer verifies a maximum-size 1232-byte round trip under BIOS and UEFI
with the EPYC-v4 CPU profile. This establishes QEMU protocol behavior, not
physical NIC compatibility.

The full host regression target `make test` passed after updating the DHCPv4
peer fixture to retain the original `PING`/`PONG` case and also validate the
new 512-byte staged datagram.

## 2026-12-29 — Host regression suite and firmware image builds

`make test` passed across the host suites for the BIOS build and CPU/ACPI/xHCI,
keyboard/mouse input, AFS/AEX, desktop artwork and settings, HTML/TLS, IPv4/IPv6
and services, DNS, randomness, GPT, framebuffer, compositor and memory-map
normalization. The arcade simulation, desktop, launcher, terminal, browser AEX
and wheel packet tests also passed in their targeted runs. `make uefi-build`
passed with the fixed-size mouse event ABI assertions in both kernel and
userspace headers. These are host/build checks; they do not replace firmware
execution. QEMU/OVMF runtime tests and physical AMD hardware checks remain
separate acceptance gates. GCC `-fanalyzer` builds and runs also passed for the
mouse packet path, arcade simulation, TCP stream and IPv6 reassembly tests.
ASan/UBSan linking is unavailable because the compiler references runtime
libraries that are not installed in this environment.

## 2026-12-29 — PS/2 IntelliMouse wheel path

The PS/2 auxiliary-device setup negotiates IntelliMouse four-byte packets and
decodes wheel direction and side-button bits. The 8-byte mouse syscall and
32-byte window-event record reuse reserved bytes without changing their ABI
sizes. The compositor forwards wheel delta, and terminal history/browser
scrolling are implemented at three lines per notch. `make mouse-hid-test`
checks sign conversion, side buttons, ownership and bounded queue behavior.
`make runtime-console-test` passed under OVMF/QEMU with `EPYC-v4`; QMP
wheel-up reached the foreground ring-3 AEX. `make
uefi-compositor-service-test` also passed with QMP wheel-up delivered through
the compositor IPC path and confirmed by a pixel rendered by the window client.
The same test exposed a stale title-bar coordinate and an early serial-marker
wait; the test now waits for the actual move event and checks the final
rendered coordinate. The browser QEMU fixture now serves a long page over both
HTTP and HTTPS. `make browser-qemu-test` and `make https-browser-qemu-test`
passed under OVMF/QEMU with `EPYC-v4`: wheel-down made a uniquely colored
bottom marker visible, wheel-up returned to the red start marker, and the
existing links, history, GET form, IPv6 DNS, redirects, resize, maximize,
restore, and shutdown checks still passed. `make desktop-image-qemu-test` also
passed under
OVMF/QEMU with `EPYC-v4`; after the terminal generated retained history, the
framebuffer history region changed on PageUp and changed again on PageDown,
then the rest of the desktop launch and window-control checks passed. No
physical mouse was tested.

## 2026-12-29 — IPv4 UDP/ARP integration rerun

`make ipv4-udp-qemu-test` passed with the current QEMU 11.1.4 EPYC-v4 model
under both BIOS and UEFI. The guest acquired a DHCPv4 lease, resolved the peer
with ARP, then sent and received a UDP IPv4 datagram through the Ring 3 network
service. `NETWORKING.md` now describes the ARP and UDP codecs as integrated
with `ipv6-control`; VLAN-tagged Ethernet remains unsupported. A separate
`make dhcp4-qemu-test` rerun also passed in BIOS and UEFI, checking conflict
decline and reacquisition, T1 renewal, and T2 Rebind.

## 2026-12-29 — BIOS and UEFI system-disk regression

The GPT system-disk tests now copy sparse GPT and ESP fixtures by allocated
extent, preserving empty ranges instead of materializing zero-filled sectors.
This prevents the disposable test set from exhausting the task volume. With
QEMU's EPYC-v4 profile, `make system-disk-qemu-test` and
`make bios-system-disk-qemu-test` passed: the desktop booted from its own AFS
partition on VirtIO and NVMe, first-boot IID provisioning persisted unchanged,
unrelated-disk writes stayed isolated, duplicate ESP identities were rejected,
and damaged GPT or kernel inputs were rejected before handoff. Both full
desktop runs also verified icon hover, application launches, taskbar behavior
and window controls from the GPT system disk. This remains emulator evidence;
physical AMD storage and firmware are not covered.

## 2026-12-29 — Shared keyboard Caps Lock state

PS/2 and USB boot-keyboard reports now use the same Caps Lock state, so
switching between attached keyboards preserves letter case. The host test
toggles Caps Lock through PS/2, verifies uppercase from USB HID, toggles it
back through USB HID, then verifies lowercase from PS/2. `make
keyboard-hid-test` and the UEFI runtime console passed with QEMU's EPYC-v4
profile. Mixed-device behavior is covered at the decoder boundary; no physical
keyboard controllers were tested.

## 2026-12-29 — Independent PS/2 Shift tracking

The PS/2 set-1 decoder now tracks left and right Shift separately, so
releasing one key does not cancel the other while it remains held. The host
keyboard test feeds both make/break sequences directly and verifies uppercase
then lowercase output at the correct points. `make keyboard-hid-test` passed;
`make runtime-console-test` also passed under OVMF/QEMU with `EPYC-v4`,
including the ordinary PS/2-to-shell input path. This does not add alternate
keyboard layouts or cover physical controllers.

## 2026-12-29 — Exhaustive xHCI interrupt interval encoding

The xHCI host test checks full-speed `bInterval` inputs from 1 through 255 ms,
USB-valid low-speed values from 10 through 255 ms, and high/SuperSpeed values
from 1 through 16, including the encoded xHCI interval for each value. It
rejects the invalid low-speed values from 1 through 9 ms. Runtime HID reports
remain verified only at the intervals supplied by QEMU's current keyboard and
mouse models;
QEMU 11.1.4 does not expose a low-speed HID case and rejects
`usb-mouse,usb_version=3` with `Invalid usb version 3 for usb hid device`. This
is encoder unit coverage, not runtime USB evidence.

## 2026-12-29 — AMD CPU profile coverage

Expanded the CPU QEMU matrix to boot BIOS and UEFI with EPYC-v1 through
EPYC-v4 plus QEMU's EPYC-Genoa-v1 model, retaining Nehalem coverage and the
BIOS rejection check for a CPU profile without NX. The assertions verify
reported vendor, family, baseline feature mask, topology and successful boot.
This coverage uses QEMU-defined CPU models and does not establish physical
AMD compatibility.

## 2026-12-29 — xHCI disconnect observation

The timer poller now checks `PORTSC` for every enumerated slot. When a device
is removed, the kernel marks that slot disconnected, stops re-arming its HID
interrupt transfer and reports the root port and slot over serial. The
multi-device BIOS QEMU test removes the mouse through QMP and observes port 6,
slot 2 disconnect while the keyboard path remains independently enumerated.
DMA pages and slot contexts are deliberately retained: safe reclamation needs
an asynchronous Disable Slot command/completion path, which is still open.
`make xhci-test` passed, and `make xhci-multi-qemu-test` passed with the local
QEMU binary. Physical USB, hotplug re-enumeration and UEFI report delivery
remain unverified.

## 2026-12-29 — Asynchronous xHCI slot release

After disconnect observation, the timer poller now posts a nonblocking
`Disable Slot` command and matches its completion by command TRB address and
slot ID. A successful completion clears the DCBAA entry and returns the six
device-owned DMA pages to the allocator; a failed completion leaves them
owned. Deferred transfer and command events for the retired slot are discarded
before its slot state is cleared. The BIOS QEMU multi-device test removes the
mouse through QMP, waits for the disconnect and slot-release serial markers,
then sends another keyboard keydown and keyup and observes both completions.
`make xhci-test` and `make xhci-multi-qemu-test` passed. Root-port reset,
addressing and control transfers still block, so hotplug re-enumeration, UEFI
HID delivery and physical USB remain open.

## 2026-12-29 — Timer-driven xHCI hotplug port reset

After a removed device's slot and DMA are reclaimed, the controller now watches
unoccupied root ports. A QMP-added device starts a port reset without a busy
wait; later timer polls observe reset completion, acknowledge the reset-change
bit, and confirm connection, port enable and speed. The multi-device BIOS QEMU
test adds a replacement mouse and observes port reset completion at speed 3
while the original keyboard continues to deliver reports. `make xhci-test` and
the integrated QMP test passed. The replacement device is not yet given a new
slot, addressed or configured, so HID input from a hotplugged device is still
unsupported.

## 2026-12-29 — Asynchronous xHCI hotplug slot enable

After reset completion, the timer state machine now posts `Enable Slot`,
matches the command completion by its TRB address, validates the returned slot
ID and records a provisional port/slot association. A failed or invalid
completion is reported and does not create device state. The QMP test now adds
a replacement mouse and verifies the returned slot at speed 3 after root-port
reset. `make xhci-test`, `scripts/build.sh`, and `make xhci-multi-qemu-test`
passed. The slot still lacks Device Contexts and USB address, so configuration
transfers and hotplugged HID input remain pending.

## 2026-12-29 — Asynchronous xHCI hotplug HID enumeration

The enabled slot now receives DMA-backed Slot, Endpoint 0, and transfer-ring
contexts and is addressed without blocking the timer. Its state machine fetches
the Device and Configuration Descriptors, validates the device's Endpoint 0
packet size, selects a supported boot-HID interface, configures its interrupt
endpoint, and sends `SET_CONFIGURATION` and `SET_PROTOCOL(boot)`. The global
HID poller now preserves control-transfer events for slots that are still
enumerating instead of consuming them as unrelated HID traffic. The QMP test
removes a mouse, confirms the keyboard still works, adds a replacement, waits
for its HID-ready marker, then injects motion and a button press and requires
the matching mouse report to reach the foreground input queue. `make xhci-test`,
`scripts/build.sh`, and
`make xhci-multi-qemu-test` passed after this change. That initial run was BIOS
QEMU; the later UEFI hotplug run is recorded below. Wider HID speed/interval
coverage and physical AMD controllers remain untested.

## 2026-12-29 — UEFI xHCI hotplug coverage

The multi-device QMP test now runs against the GPT system disk through OVMF as
well as BIOS. It copies a disposable variable store, boots Q35 with i8042
disabled, verifies simultaneous keyboard/mouse input, removes the mouse,
confirms asynchronous slot teardown while keyboard input continues, and adds a
replacement mouse. The replacement reaches HID-ready state and the injected
relative motion/button report reaches the foreground input queue. The UEFI run
passed with the local QEMU and OVMF artifacts. Physical AMD controllers and
additional HID speed/interval combinations remain unverified.

## 2026-12-29 — Full-speed xHCI HID intervals

The interrupt Endpoint Context interval is now derived by speed. Full-/low-
speed `bInterval` is converted from 1 ms frames to the nearest lower xHCI
power-of-two microframe interval; high-/SuperSpeed retains the exponent mapping
for values 1 through 16. The host test covers full-speed intervals 1 and 10,
low-speed interval 255, high-/SuperSpeed boundaries, and invalid values. A QEMU USB
1.1 full-speed mouse reports speed ID 1 and `bInterval=10`, then delivers
relative motion and a left-button event with i8042 disabled under both BIOS
and UEFI. Full-speed boot keyboard keydown/keyup reports pass under BIOS and
UEFI using the full-speed test targets; high-speed keyboard input also passes
under UEFI. The local QEMU 11.1.4 HID models accept USB 1.1 as full-speed and
reject `usb_version=3`, so the SuperSpeed HID report path cannot be exercised
with these built-in models. The built-in USB HID models expose no low-speed
selection. Low-speed devices and physical AMD controllers remain unverified.

## 2026-12-29 — Full-speed asynchronous xHCI hotplug

The multi-device QMP test can select the speed of the replacement mouse. With
QEMU USB 1.1 (`usb_version=1`), both BIOS and UEFI runs remove the original
high-speed mouse, reclaim its slot and DMA after `Disable Slot`, keep keyboard
input working, then reset the new port and complete `Enable Slot` and
`Address Device` for a speed-ID 1 replacement. The async state machine fetches
the descriptors, configures the HID endpoint/protocol, and delivers the
injected relative motion/button report. The new Make targets
`xhci-multi-full-speed-hotplug-qemu-test` and
`xhci-multi-full-speed-hotplug-uefi-qemu-test` cover these runs. Low-speed and
SuperSpeed device reports and physical AMD controllers remain unverified.

## 2026-12-29 — Reject invalid low-speed HID polling intervals

The xHCI interrupt interval encoder now rejects low-speed HID endpoint
`bInterval` values below 10 ms, matching USB 2.0's low-speed interrupt range.
Full-speed values 1 through 255 ms and low-speed values 10 through 255 ms are
covered exhaustively by the host test, including their xHCI exponent encoding;
the boundary at 9/10 ms is asserted directly. `make xhci-test` and the full
`make test` host suite passed. QEMU still does not provide a low-speed HID
runtime case, so this change is validated at the encoder boundary only.

## 2026-12-29 — Validate speed-specific xHCI HID endpoint parameters

Endpoint-context preparation now uses a pure validator for the parsed boot-HID
endpoint and negotiated root-port speed. It verifies an IN address with a
nonzero endpoint number, a supported boot protocol, the minimum report size,
the 8/64/1024-byte packet ceilings for low/full/high-or-SuperSpeed, and a valid
speed-specific polling interval. It returns the Device Context Index and
encoded interval consumed by the DMA context builder. Host tests cover all
four speed IDs, low-speed packet and interval boundaries, full-speed packet
overflow, and invalid endpoint addresses. `make xhci-test`, the BIOS image
build, and the full `make test` host suite passed. No new low-/SuperSpeed QEMU
runtime coverage is claimed.

## 2026-12-29 — Multi-device hotplug after endpoint validation

Rebuilt the BIOS and UEFI system images with the speed-specific HID endpoint
validator and reran multi-device xHCI tests. High-speed keyboard/mouse input,
mouse disconnect, `Disable Slot` completion and DMA reclamation, keyboard
continuity, and replacement mouse enumeration/report delivery passed under
both BIOS and UEFI. The same removal/re-enumeration flow with a full-speed
replacement mouse also passed under both firmware paths. QEMU provides the
runtime evidence here; low-speed and SuperSpeed input and physical AMD USB
controllers remain unverified.

## 2026-12-29 — xHCI primary event ring MSI-X

After the kernel installs the BSP IDT and enables the local APIC, xHCI now
programs one masked MSI-X table entry, enables the primary interrupter and
routes its vector to the BSP. The interrupt top half drains DMA event TRBs into
a bounded 512-entry kernel queue; the existing timer path consumes queued
events and advances HID/hotplug state machines. If MSI-X setup is unavailable,
the timer continues reading the hardware event ring directly. BIOS QEMU
keyboard and mouse tests require MSI-X activation and a handled interrupt
before accepting injected input. Full-speed keyboard and mouse tests plus
multi-device and hotplug regressions passed in BIOS and UEFI QEMU. `make test`
also passed. `make xhci-poll-fallback-qemu-test` built a PIC-only configuration
and verified that a QMP-injected keyboard report reached the terminal through
the PIC timer fallback when MSI-X was unavailable. This is QEMU evidence only;
physical xHCI routing remains unverified.

## Goal

Build an independent x86-64 operating system, initially aimed at AMD computers. The source is original project code and follows firmware and hardware standards where interoperability requires them. This is a long-running project; the current artifacts are development images, not an installer.

## Confirmed state

- [TLS protocol components](TLS_PROTOCOL.md) provide SHA-256, HKDF, X25519,
  ChaCha20-Poly1305, TLS 1.3 key derivation and encrypted records. Published
  vectors run in host and AEX tests. A TLS 1.3 client handshake interoperates
  with the host TLS server. A restricted native RSA/X.509 verifier checks
  ordered certificate chains and DNS identities using provisioned roots.
  QEMU replays a host exchange with an AFS trust bundle and the kernel UTC
  clock. The browser supports the restricted HTTPS profile with a provisioned
  trust bundle. An independent security review remains open.

- [AETHER Web](BROWSER.md) opens AFS HTML documents and retrieves HTTP and HTTPS pages
  through IPv6 DNS and TCP. Its bounded HTML and CSS renderer supports links,
  history, scrolling and fragment navigation. GET navigation follows bounded
  HTTP redirects; UEFI QEMU tests cover relative 302 redirects over HTTP and
  authenticated HTTPS. The compositor supports resizable windows and batched
  bitmap drawing. The browser remains an early document viewer without
  JavaScript or image rendering.

- C AEX programs support initialized and zero-filled local-exec thread-local
  storage. The runtime creates a separate block per thread and the kernel
  restores its FS base on return to user mode. See [Thread-local storage](TLS.md).

- AEX programs can map and release guarded anonymous pages and link a C allocator with splitting, coalescing and shared-thread synchronization. See [Dynamic user memory](USER_MEMORY.md) for limits and tests.

- User threads share their creator's address space and use separate guarded
  stacks. The kernel retains the address space until its last task is reaped.
  `make threads-qemu-test` verifies joining, shared data, stack faults,
  termination and lifetime under BIOS and UEFI with 1, 2, 4 and 8 virtual CPUs.
  See [User threads](THREADS.md) for limits and ownership.

- Custom BIOS stage 1 and stage 2 boot a freestanding kernel through QEMU/SeaBIOS.
- The original UEFI PE32+ loader reads a separate kernel file, captures the UEFI memory map, exits boot services, and enters the kernel under QEMU/OVMF. BIOS and UEFI startup also enumerate PCI configuration mechanism #1 read-only, with up to 128 recorded functions.
- UEFI boot-info v2 carries the GOP framebuffer base, extent, dimensions, stride, and RGBX/BGRX pixel format. The kernel validates the complete range against its 4 GiB identity map and draws the initial status console there; BIOS retains VGA text output. QEMU/OVMF reports 1280x800 BGRX8, and a captured screenshot confirms the drawn text and colors.
- Both paths validate the versioned kernel image header and FNV-1a corruption check. BIOS rejected a changed embedded kernel; UEFI rejected empty, truncated, and changed kernel files.
- Kernel entry installs an AETHER GDT, reloads CS and data selectors, clears the linker-defined BSS range before switching to the kernel stack, and calls C only after that initialization. The kernel creates a TSS and IDT and provides a dedicated IST stack for vector 8.
- The kernel is compiled with `-mgeneral-regs-only`. User x87, MMX, MXCSR and XMM state is saved per task. See [Floating-point state](FLOATING_POINT.md). PIT IRQ0 and COM1 receive IRQ4 run during the normal AFS AEX session; PS/2 IRQ1 is enabled only when controller initialization succeeds. Other 8259 PIC IRQs remain masked.
- The linker now defines `kernel_end` after all BSS objects. The latest build reports a 1,355,776-byte memory span and a 61,516-byte kernel file, so UEFI reserves the bitmap allocator, page tables, and device-driver state before handoff; BIOS reservation uses the same full span. That build reserved a 96 KiB BIOS kernel slot.
- `make exception-test` builds isolated per-case BIOS/UEFI images. `#UD`, `#DE`, general `#PF`, read-only 4 KiB write `#PF`, and `#DF` with `DOUBLE FAULT IST=ok` pass on both firmware paths.
- Exception diagnostics print RIP, CS, RFLAGS, all saved general-purpose registers, and CR2 for page faults before halting.
- The two-bitmap physical allocator converts UEFI conventional descriptors and BIOS E820 records into a versioned AETHER region list, manages pages below 4 GiB, and applies reserved firmware ranges after usable ranges so reservations win overlaps. Its startup test runs 32 rounds of 16 unique allocations, frees them in reverse order, checks free-count restoration, and rejects invalid frees. When RAM above 1 GiB exists, it also allocates and frees a high physical page. BIOS marks an incomplete 64-record enumeration and disables the allocator instead of trusting a truncated map.
- The kernel replaces firmware page tables with its own PML4, PDPT, and four page directories, identity-mapping 0–4 GiB with supervisor 2 MiB pages. It splits large pages into 4 KiB entries for supervisor map/unmap and translation, invalidates TLB entries, and enables CR0.WP. Empty leaf tables are freed; contiguous uniform leaf tables coalesce back into a 2 MiB map and are returned to the allocator. The startup test covers both reclamation paths, a virtual address above 1 GiB, and the 4 GiB map boundary on BIOS and UEFI. Read-only writes also fault with the expected CR2.
- After the kernel map is active, each new allocator page is zero-filled before return. BIOS and UEFI startup tests dirty, free, and reacquire a low page and a page above 1 GiB, verifying every 64-bit word is cleared.
- Address-space support creates independent roots with a shared supervisor-only 0–4 GiB kernel map and a bounded 4–512 GiB user window. BIOS and UEFI startup tests map the same user virtual address to separate physical pages, switch CR3, verify the contents stay isolated, unmap the pages, reclaim empty tables, and destroy both roots. A minimal CPL3 image writes to a user page, returns through `int 0x80`, faults on an unmapped stack guard, resumes at a controlled user label, then faults on a supervisor-page read. The kernel checks both `#PF` codes and CR2 values, saved privilege state, and stored data. Teardown releases page-table pages, not caller-owned data frames.
- Each address space tracks up to 32 user regions, enforces read/write/execute policy without allowing writable+executable pages, and reserves optional unmapped guards. User mappings default to NX; executable permission is explicit. Region removal leaves caller-owned frames intact.
- NX is enabled only after CPUID reports support. The kernel maps linker-delimited text read-only/executable, rodata read-only/NX, and data+BSS read/write/NX, with CR0.WP enforcing supervisor read-only pages. Separate roots share a supervisor-only high kernel arena. Its first 64 MiB supports up to 16 owned regions with one unmapped guard page on each side; regions are read/write or read-only and always NX. Read-only allocations also have their low identity aliases made read-only until region destruction. Startup verifies section permissions, guard gaps, high-address writes, visibility across CR3 switches, read-only aliases, and release.
- CPL3 executes from an explicitly executable page, writes to NX data, recovers from an unmapped stack guard, attempts instruction fetch from the NX data page, then verifies the supervisor-read fault. The handler checks the instruction-fetch page-fault bits and CR2 before resuming at a controlled user label.
- The kernel heap uses 16-byte-aligned first-fit blocks backed by supervisor-only NX regions with guard pages. It splits blocks, coalesces adjacent frees, grows on demand, zeroes `calloc` results, rejects overflow/invalid/double frees, and releases empty secondary regions while keeping one warm region. It remains single-CPU and unsynchronized.
- The VirtIO block driver supports legacy and modern PCI interfaces, allocates its split queue from contiguous pages, and supports transfers of up to eight 512-byte sectors and read-ahead. See [VirtIO PCI transport](VIRTIO_PCI.md). It negotiates read-only and flush features; the QEMU test verifies sector persistence and flush. No host partition is accessed.
- AFS v1 has host format/populate/inspect/check tools, a kernel mount, root-file lookup/read, and journaled file create/replace. Ring-3 ABI calls can read by offset or create/replace files with up to 64 KiB per call. The kernel validates superblocks, geometry, alternating redo headers, bitmap, inode and directory checksums, extents, and allocation. Updates use copy-on-write and require device `FLUSH`; unsupported devices remain read-only. Kernel images are capped at 4 GiB, while host tools support up to 1 TiB.
- AEX v1 defines a bounded flat x86-64 executable image with CRC-32 validation, separate read-only/executable code and read/write/NX data, zero-initialized BSS, and a guarded user stack. The kernel loads AEX files from mounted AFS into a fixed twelve-slot task pool, leaving ten slots for AEX tasks. BIOS QEMU checks initialized data and zeroed BSS for a root image and a later filename-authorized child image, verifies exit cleanup, and rejects a checksum-damaged executable.
- Syscall ABI v1 defines version query, bounded COM1 input/output, cooperative yield, bounded copied IPC, task exit/create/wait/status, and bounded AFS read/write/list calls. `TASK_CHILDREN` enumerates only caller-owned direct children and their exit states. `TASK_STATUS` reports READY, RUNNING, BLOCKED, or EXITED for any caller-owned immediate child; an EXITED result includes the child's exit value in RDX while it remains a zombie. The kernel checks user ranges page by page, allows each parent up to four direct children, returns opaque handles, and reclaims task mappings and frames on exit. BIOS QEMU verifies invalid pointers, oversized requests, missing files, parent/child messaging, file read-back, and host-visible persistence. AFS authority can be delegated globally or to up to eight exact root filenames per task; filename-scoped rights do not grant directory listing.
- The default `init.aex` shell accepts input from COM1 and a translated PS/2 keyboard: `help`, `version`, `ls`, `cat <root-file>`, synchronous `run <root-aex>`, concurrent `start <root-aex>`, `status`, nonblocking `reap`, `wait N`, `stop N`, bare `wait`, and `exit`. Before the prompt it reads optional `services.cfg` and launches up to four newline-separated AEX names; services receive no AFS rights, bad entries are skipped, and files larger than 256 bytes are rejected. See [SERVICES.md](SERVICES.md). `CONSOLE_READ` prefers queued COM1 bytes, then PS/2 input; IRQ4 and IRQ1 wake a blocked reader. The PS/2 driver supports translated set-1 US ASCII with Shift, Caps Lock, Enter, Backspace, and Tab. If the controller is unavailable, COM1 remains usable.
- QEMU's `qemu64` profile reports `AuthenticAMD`, which is emulator-provided. No physical AMD machine has been tested.

## Verification run

Using the local QEMU 11.1.3 bundle, SeaBIOS and OVMF, `qemu64`, and 256 MiB guest RAM:

- `make test` passed.
- Host memory-map tests passed for BIOS/UEFI reserved-range overlap precedence and rejection of incomplete, partial, or overflowing maps.
- A dedicated QEMU image forced the E820 64-entry truncation branch; the kernel booted, reported the incomplete map, and did not initialize the allocator.
- BIOS and UEFI serial logs report these passing markers: `Virtual memory self-test: PASS`, `Address-space isolation self-test: PASS`, `Kernel NX and region lifecycle self-test: PASS`, `Kernel heap self-test: PASS`, `AETHER CPL3 console write: PASS`, `Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS`, and `Cooperative task switching and isolated IPC self-test: PASS`, plus `AETHER PCI inventory devices=... complete`. The checks cover kernel section permissions, guarded kernel allocations, heap growth/reclamation/coalescing, address-space isolation, CPL3 protection faults, and two-way IPC plus task teardown.
- `make qemu-test` passed the normal BIOS boot, damaged-kernel rejection, and E820 truncation case.
- `make exception-test` passed `#UD`, `#DE`, general `#PF`, read-only `#PF`, and `#DF`/IST on BIOS and UEFI using the local QEMU bundle configured through `AETHER_QEMU`.
- `make uefi-test` passed normal UEFI boot and rejected empty, truncated, and changed kernel files.
- The current `make uefi-test` run additionally required and passed GOP handoff validation: QEMU/OVMF supplied 1280x800 BGRX8 with stride 1280. A QEMU `screendump` pixel test verified the background, top bar, title glyph, body glyph, and separator; the captured image is `docs/assets/aether-uefi-gop-qemu.png`. Host tests cover malformed framebuffer ranges and modes, and memory-map tests confirm GOP pages are withheld from the allocator.
- `make user-session-test` passed the serial shell, AFS and child-process cases plus QMP-injected PS/2 input: QEMU entered `version` and `exit`, the shell reported ABI v1, IRQ1 counted 13 translated make codes, and UART input stayed at zero for that test. The repeated blocked-reader wakeups also exercised the repaired idle-frame reuse path.
- `make runtime-console-test` passed under OVMF: the shell accepted `version` from PS/2, rendered AEX output into GOP, displayed the static caret, parsed `ESC[31m`/`ESC[0m` as red foreground/reset, processed 25 help commands plus exit over COM1, and retained visible text near the bottom after scrolling. QEMU screenshots are `docs/assets/aether-uefi-runtime-console-qemu.png` and `docs/assets/aether-uefi-console-ansi-qemu.png`.
- `make test` passed the compositor host suite. The same kernel self-test passed during BIOS and UEFI QEMU boots with `AETHER_QEMU_CPU=EPYC-v4`; `make runtime-console-test` also passed under that UEFI profile. It covers two ordered 32-bit ARGB layers, alpha-over-alpha blending, negative-origin clipping, destination padding, and invalid geometry. The test caught and fixed a UEFI relocation issue caused by static absolute pointers in the layer table.
- Graphics-surface continuation: ABI v1 syscalls 16–19 now create, update, present, and destroy one kernel-owned surface per task. `make runtime-console-test` passed under QEMU/OVMF with `AETHER_QEMU_CPU=EPYC-v4`: the AEX checks invalid dimensions, duplicate creation, foreign/invalid handles, oversized and unmapped update buffers; the screenshot test verifies opaque red and green pixels, half-alpha blue over the desktop, and a transparent pixel; stopping the task removes its surface and restores the desktop pixel. This is QEMU/OVMF evidence only. BIOS has no GOP surface path; the user-space compositor prototype and limits are described below.
- Foreground-input continuation: ABI v1 syscall 20 reads a translated PS/2 byte only from the owner of the highest-order visible GOP surface; the IRQ path tags each byte with that owner and discards pending events when a task exits. The shell leaves PS/2 bytes for the foreground app while continuing to receive COM1 commands. `make runtime-console-test` passed with two simultaneous AEX surfaces: the lower task observed `-EACCES` while covered; QMP `z` was queued for the overlay and discarded when it exited unread, and a later `x` reached the lower app after focus returned. Captured pixels verify both surfaces before and after focus change. This is UEFI/OVMF QEMU evidence; mouse input and physical hardware remain untested.
- PS/2 auxiliary input: IRQ12 is enabled only when the auxiliary device acknowledges setup. The driver decodes standard three-byte and negotiated four-byte IntelliMouse packets, normalizes signed wheel delta, and tags each event with the foreground task captured at packet start; ABI syscall 21 copies relative deltas, button bits, and wheel delta to ring 3 and queued events are discarded on task exit. `make runtime-console-test` passes under UEFI/OVMF with QMP movement, left-button, and wheel-up events; `make uefi-compositor-service-test` also checks wheel delivery through window IPC. This does not establish physical mouse compatibility.
- Blocking IPC and service-channel continuation: ABI syscall 22 blocks without sender output; 23 is nonblocking with sender output; 24 blocks and returns sender output; 25 grants send-only permission between direct siblings; 26 checks liveness only for explicitly granted peers. `make blocking-ipc-test` exercises wait/wake in BIOS QEMU; `make ipc-service-test` verifies scoped grants, denial of unrelated handles, peer-liveness disclosure boundaries, no AFS rights for the client, sender reporting, and a complete AEX request/reply. Both check kernel-observed block/wake counts. Mailboxes still hold one message; the compositor is a fixed shell-recognized service, not a general service registry.
- User-space compositor focus, input, and client cleanup: version-1 focus events report gain/loss per window. Dirty focus state is coalesced until the client's one-message IPC mailbox accepts it; input still uses a separate 16-event queue. The service polls foreground `INPUT_KEY_READ` and `INPUT_MOUSE_READ`, hit-tests pointer coordinates, raises/focuses on left press, routes mouse events to the hit window and keys to the focused owner. ABI syscall 26 reports a peer alive only while the caller's explicit IPC grant still names a live task; task exit revokes that grant, allowing the compositor to close the client's windows and repaint without waiting for another event. The 8x10 black-and-white cursor is drawn above windows; old and new bounds are repainted on movement. `make uefi-compositor-service-test` under OVMF/QEMU with `AETHER_QEMU_CPU=EPYC-v4` verified cursor tip/fill pixels, movement and old-position restoration, the normal init/services.cfg/shell flow, window pixels, focus loss/gain across overlapping clients, QMP mouse/key delivery, five clients that exited without `CLOSE`, desktop restoration, and a fifth launch proving window capacity was reclaimed. It then stopped the compositor and exited the session normally. This is emulator evidence only; there is no physical AMD test.
- Compositor update batching: each damaged scanline now uses one contiguous surface update for up to the full 640-pixel surface width, instead of splitting wide rows into 128-pixel calls. The full `make uefi-compositor-service-test` passed under OVMF/QEMU with `AETHER_QEMU_CPU=EPYC-v4` after the change, preserving cursor, window, focus, input, cleanup, and shutdown checks. This validates output behavior; no wall-clock performance benchmark was run.
- Interactive window resizing: the compositor captures the bottom-right 8x8 grip, clamps dimensions to the 16-pixel minimum and available surface bounds, and preserves/clears pixel storage across shrink and growth using a fixed 120-pixel row stride. `make uefi-compositor-service-test` under OVMF/QEMU with the emulated `EPYC-v4` profile verifies resize border, exposed desktop, retained overlap, and cleared pixels after regrowth. Boundary-clamp behavior is implemented but is not covered by the current pixel acceptance test. This is not physical AMD/display evidence.
- Client-requested window resizing: IPC operation `RESIZE` accepts a target client width/height for an owned window, rejects values below 16 pixels, beyond the 120-pixel cap, or outside the surface, and redraws the union of old/new frame bounds. The UEFI compositor test exercises an oversized request and verifies `-EINVAL` leaves pixels unchanged, then requests 90x90 and checks retained content and exposed desktop. OVMF with the emulated `EPYC-v4` profile passed; no physical display was tested.
- Reusable window-client C interface: `userspace/include/window_client.h` handles the compositor bootstrap, versioned request/reply exchange, buffering of interleaved focus/input events, and open/fill/move/resize/close/event helpers. The demo client uses this API instead of its own IPC transport and event queue. The existing OVMF/QEMU compositor acceptance test passed after the refactor; it continues to exercise each helper used by the demo and both resize outcomes.
- Overlap-aware window damage: redraw now carries the old and new window/cursor bounds as separate rectangles, avoiding repaint of the empty gap during moves. Pairs merge only if their combined bounding box costs no more pixels than separate updates. Active windows are ordered by z-order once per batch; all requested rectangles are recomposed bottom-to-top and the kernel surface is presented once. OVMF/QEMU service acceptance passed with overlapping clients and verifies the lower window reappears at the moved window's exposed old location. No timing benchmark was run.
- AEX memory/window capacity: the AEX v1 data+BSS ceiling is now 256 KiB, with host and kernel validator tests for the exact limit and one byte over; the ring-3 data region was extended and the guarded stack moved so those regions remain disjoint. The compositor uses that budget for four 120x120 ARGB window buffers, and the UEFI service test checks the maximum window's bottom-right pixel. QEMU/OVMF validates this service path; physical hardware remains untested.
- Window decoration and move: the compositor draws a 1-pixel frame, a 16-pixel `AETHER` title bar with focus colors, and captures left-button drags from the title bar while clamping the frame to the surface. The UEFI QMP acceptance test verifies title glyph/color pixels, a moved window, the newly exposed lower title bar, preserved content, and subsequent client cleanup under the OVMF/EPYC-v4 emulator profile. Drag and IPC resizing are also covered by the current service acceptance test; this remains emulator rather than physical-display evidence.
- IPC regression validation: `make test`, `make user-session-test`, `make blocking-ipc-test`, `make ipc-service-test`, `make uefi-test`, and `make runtime-console-test` passed after the kernel ABI changes. BIOS and UEFI execution used QEMU's emulated EPYC-v4 profile where configured; this is not a physical AMD test.
- Regression checks after the input-routing change: `make test` passed (15 AFS host tests, 4 AEX host tests, kernel AEX validator, image structure, framebuffer, compositor, and memory-map tests); `make user-session-test` passed BIOS AFS startup, fallback, file access, child/service controls, and QMP PS/2 console input; `make uefi-test` and `make runtime-console-test` passed under OVMF with `AETHER_QEMU_CPU=EPYC-v4`. `git diff --check` and Python bytecode compilation for the runtime test passed.
- BIOS `make qemu-test`, UEFI `make uefi-test`, and `make runtime-console-test` also passed with `AETHER_QEMU_CPU=EPYC-v4`, QEMU's emulated AMD EPYC v4 profile. The runtime screenshot test now waits for all help lines and the returned prompt before capturing; the earlier prefix-only wait could capture mid-output on the slower profile. This is emulator coverage, not a physical AMD test.
- `make blocking-input-test` passed after the idle-frame fix, confirming the kernel still idles while a parent is blocked, wakes on UART, and resumes task status/wait operations.
- UEFI QEMU with 256 MiB reported 51,951 allocator-managed conventional pages and 51,536 free pages (201 MiB), then passed the allocator, page-zeroing, VM, address-space, region, heap, task, and CPL3 self-tests.
- BIOS QEMU reported 65,407 allocator-managed pages and 64,992 free pages (253 MiB), then passed the same allocator, VM-region, and CPL3 tests.
- `bash -n scripts/*.sh` passed.
- `make high-memory-test` passed on BIOS/SeaBIOS and UEFI/OVMF with 2 GiB guests. BIOS reported 262,112 free pages above 1 GiB; UEFI reported 252,614. The allocator startup test requires and exercises a successful allocation/free in that range; page-zeroing, VM, heap, syscall ABI, and CPL3 tests pass in both 2 GiB configurations.
- `make virtio-blk-test` passed with the bundled QEMU 11.1.3 and `disable-modern=on`: guest read/write/read-back and negotiated flush succeeded on a disposable raw image, and host-side verification confirmed persistence.
- `make aex-test` passed four host-side format tests and a C host test of the same AEX validator linked into the kernel.
- `make afs-test` passed 15 host-side tests covering formatting, insertion, empty files, separate extents, journal-header fallback/rejection, refusal of existing paths/symlinks/duplicate or unsafe names, size validation, truncation, and metadata corruption.
- `make afs-mount-test` passed BIOS QEMU runs: ring-3 code created and read back a 5,000-byte file spanning two AFS blocks, read a non-zero range across a block boundary, checked EOF, missing-file and invalid-range/name/size errors, and the host verified file contents after a second boot. The same run exercised two simultaneous sibling children, status and wait by handle, child reaping, bidirectional IPC, kernel file replacement, prepared-journal recovery, and corrupt-image rejection.
- The AFS test build exposed an orphan `.user_task` linker section overlapping `.data` in the larger test kernel. The linker now places it explicitly in the read-only output section; the 49,220-byte test kernel linked and the AFS QEMU suite passed.
- `make user-session-test` passed with the default kernel image: BIOS QEMU mounted an AFS VirtIO disk, ran `examples/init.S` as `init.aex` in ring 3, accepted `help`, `ls`, empty `status`, `exit`, `cat note`, `run demo`, `start demo`, and `wait`; listed the AFS root; printed a 747-byte file through repeated ring-3 `AFS_READ` calls; launched four concurrent children, rejected a fifth at the configured shell limit, queried all four states, and waited for all four. Separate BIOS boots verified two configured services start and reap, a missing executable is skipped while the next entry launches, a 257-byte list is rejected, and no-init fallback remains clean.
- `make preemption-test` passed in BIOS QEMU. The child printed `AETHER CHILD DONE` before the parent printed `AETHER PARENT DONE`, while both ran CPU-bound loops; the parent then reaped the exited child through `TASK_WAIT` and the AFS session ended.
- `make blocking-input-test` passed in BIOS QEMU with the PIT active. The parent blocked in `CONSOLE_READ`, its worker ran and exited, the kernel entered the idle loop, UART IRQ4 woke the parent, `TASK_STATUS` returned EXITED and the expected exit marker, `TASK_WAIT` reaped the child, and the session ended after exactly two received bytes.
- The blocking-input test also caught and fixed an idle-frame stack bug: a synthetic ring-0 frame must carry a valid stack pointer for interrupt return. The same test now observes PIT and UART IRQs while the kernel is idle.
- `make exception-test` passed the deliberate `#UD`, `#DE`, general/read-only `#PF`, and `#DF`/IST cases on BIOS and UEFI after the scheduler changes.
- Final validation for this milestone: `make test` passed (15 AFS tests, 4 AEX tests, kernel AEX validator, image structure, and memory-map normalization); `make afs-mount-test` passed BIOS QEMU multi-child status/wait/reap, access-control, persistence, journal recovery, and corruption checks using the local QEMU bundle; `make user-session-test` passed init/fallback, `cat`, synchronous `run`, four concurrent `start` children with fifth-child rejection, `wait`/reap, configured service startup, invalid-entry continuation, and oversized-list rejection; `make preemption-test` and `make blocking-input-test` passed. The scoped child read only `payload.bin`, wrote only `childout`, launched and waited for delegated `smoke.aex`, was denied other filenames and listing, and could not delegate an unowned WRITE right. Invalid capability pointers, table sizes, and masks were rejected. `git diff --check`, shell syntax checks, and assembly checks passed.
- `make uefi-test` also confirmed the no-block-device fallback on OVMF; the AFS-backed init launch itself has BIOS QEMU coverage so far.
- Current shell-process-control continuation: `make user-session-test` passed under BIOS QEMU. An out-of-range `wait 5` preserved the four-child list; `reap` collected completed children and bare `wait` collected the remaining one. The shell then started a CPU-bound child and a short child, `wait 2` reaped the short child while retaining its active sibling, `reap` returned without blocking, and bare `wait` finally collected the slow child. `stop 1` then terminated another CPU-bound child, reclaimed its handle so init could start a replacement, and a child-side attempt to terminate its parent was rejected with `-EBADF` in the AFS mount test. The same run passed no-init fallback, AFS `cat`, configured-service startup, missing-entry continuation, and oversized-list rejection.
- Current window-application continuation: `start-read FILE` launches an AEX with the AFS read right while existing `start FILE` remains default-deny. `userspace/file_manager_client.c` lists the AFS root, renders a keyboard-selectable window, reads the selected file, and proves writes remain denied. `make user-session-test`, `make test`, freestanding AEX build checks, and `make uefi-compositor-service-test` passed; OVMF/QEMU used the emulated EPYC-v4 CPU profile. These are emulator checks, not physical AMD hardware validation.
- Current network milestone: the transitional/modern VirtIO-net driver exposes bounded raw frames to tasks with the network right. The Ring 3 control service now handles stable opaque IPv6 addresses, bounded DAD retry, neighbor discovery/resolution, router and prefix state, DHCPv6, DNS, UDP, and TCP. `make virtio-net-test`, `make neighbor-qemu-test`, `make udp-qemu-test`, `make dhcp6-qemu-test`, `make dhcp6-info-qemu-test`, `make tcp-qemu-test`, and `make tcp-pmtu-qemu-test` passed on BIOS and UEFI QEMU. The PTB test validates a real quoted TCP packet and the 1500-to-1280 resegmentation path. The desktop QEMU test also verifies random per-install IID secret provisioning, AFS readback, and exact-file delegation. Physical NICs and broader protocol conformance remain open.
- `make secure-uefi-test` passed with OVMF/QEMU EPYC-v4: it exercised confirmed and trial packages, durable attempt decrements, read-only media, exhaustion, corrupt confirmed/trial images, recovery from a damaged confirmed slot, health confirmation and torn records. At that point health confirmation was host-driven; the automatic EFI variable path is recorded below.
- On 2026-12-28, `make afs-mount-test` passed after correcting its AEX fixture: `0x10` is the valid `AFS_RENAME` right, so the invalid-mask check now uses `0x40`; child-status assertions accept READY, RUNNING, BLOCKED or EXITED as the scheduler may advance a child before the parent queries it. The suite verified multi-child wait/reap, scoped AFS access, writes across remount, journal recovery and corrupt-image rejection in BIOS QEMU.
- On 2026-12-28, `make test`, `make secure-uefi-test`, and `make update-qemu-test` passed. The signed-slot run covered confirmed/trial selection, durable attempts, confirmation, fallback and torn records under OVMF. Update QEMU coverage included BIOS/UEFI verification, AFS staging and readback, invalid signatures and digests, rollback, truncation/trailing bytes, capability denial and size limits. These are QEMU/host results; physical AMD boot and power-loss testing remain unverified.
- On 2026-12-28, automatic signed-trial confirmation passed under OVMF/QEMU EPYC-v4. The trial kernel persisted a generation/slot/sequence-bound EFI variable after initialization and self-tests; a second boot consumed it, wrote and read back the confirmed A/B record, and booted the confirmed slot. A stale acknowledgement was rejected after the record generation advanced, and the trial retried before producing a current acknowledgement. `make test`, `make secure-uefi-test`, `make qemu-test`, and `make uefi-test` passed. Runtime Services outside the current 0–512 GiB identity map cannot be used for acknowledgement; physical AMD firmware and power-loss behavior remain unverified. The EFI variable is not an authenticated anti-rollback store.
- On 2026-12-28, an isolated OVMF Secure Boot probe enrolled an ephemeral test certificate into `db`, signed a copy of `BOOTX64.EFI`, and booted it through to `AETHER OS BOOT OK`. A second ESP with the original unsigned loader was rejected by OVMF with `Access Denied`. The repeatable `make firmware-secureboot-qemu-test` target performs this signed-accept/unsigned-reject check. It does not provision a physical machine, sign a release, or prove physical-firmware behavior.
- The repeatable Secure Boot target now builds the actual provisioned loader path with an ephemeral kernel-update key and a separate firmware certificate. `make firmware-secureboot-qemu-test` verified the signed loader and initial kernel package, checked the manifest digest, booted AETHER under OVMF Secure Boot with the EPYC-v4 CPU model, and confirmed that OVMF rejects the same image after replacing its EFI loader with the unsigned development binary. `make secureboot-uefi-image` accepts operator-owned key files and creates the corresponding signed image plus SHA-256 manifest. Physical enrollment and AMD hardware boot remain unverified.
- TCP now negotiates classic ECN, marks data ECT(0), echoes CE with ECE and responds with congestion-window reduction plus CWR. It also handles simultaneous open using the original SYN sequence. Host framing/stream tests passed, and `make tcp-qemu-test` verified CE/ECE/CWR and simultaneous open with an independent peer under BIOS and UEFI. `make browser-qemu-test https-browser-qemu-test` verifies the ordinary active handshake under UEFI. Full TCP/ECN conformance and physical NIC behavior remain open.
- The generated GPT system disk booted the desktop in BIOS and UEFI over VirtIO-blk and NVMe. Tests covered AFS persistence/remount, unrelated disks, duplicate identity rejection and damaged GPT/kernel paths; full desktop controls passed from the GPT disk in both firmware modes. `verify_system_disk.py` accepted the 512-byte-sector image and wrote a whole-image/partition SHA-256 manifest under `build/`.
- The UEFI-only 4 KiB-sector GPT desktop image booted from a 4 KiB NVMe namespace. Its QEMU test verified AFS writes/remounts and preservation of all bytes outside the AFS partition; the standalone image verifier accepted it with logical sector size 4096.
- The IPv6 service probes its stable link-local address before becoming ready. The supervisor provisions the per-install IID secret once, verifies AFS readback and grants the network service exact-file read access. Global prefix IIDs use the same secret with prefix-specific derivation and bounded duplicate retries. Host SLAAC/IID tests and `make neighbor-qemu-test` passed; BIOS and UEFI cases cover retry, address state, cache reuse and timeout.

Useful serial logs and images are under the ignored `build/` directory. The current fixed 512-sector payload is read as eight 64-sector BIOS transfers. It reserves 4 KiB for stage 2 and 252 KiB for the embedded kernel. The hash loop advances across 64 KiB segments. A padded QEMU test verifies boot and corruption rejection beyond the previous 96 KiB limit.

## Files touched in this continuation

- `userspace/include/aether.h`, `userspace/include/window_protocol.h`, `userspace/crt0.S`, `userspace/aex.ld`, `userspace/compositor_service.c`, `userspace/window_demo_client.c`, `scripts/build-aex-c.sh`, `scripts/test-uefi-user-compositor.py`, `examples/init.S`, `Makefile`: freestanding C AEX build, bounded window IPC protocol and input events, ring-3 damage redraw/alpha blend/input-routing service, named service startup and client bootstrap, and UEFI QEMU integration validation.
- `kernel/kernel.c`, `kernel/task.c`, `kernel/task.h`, `kernel/syscall.h`, `kernel/uart.c`, `kernel/uart.h`, `kernel/keyboard.c`, `kernel/keyboard.h`, `kernel/mouse.c`, `kernel/mouse.h`, `kernel/framebuffer.c`, `kernel/framebuffer.h`, `kernel/compositor.c`, `kernel/compositor.h`: task-local console input, idle/IRQ wakeup, foreground-tagged PS/2 keyboard and mouse events, blocked IPC wakeup, sibling IPC send capabilities, GOP shell rendering/scrolling, ordered alpha composition, task-owned surface syscalls and cleanup, and IRQ12 configuration.
- `examples/graphics-surface-test.S`, `examples/graphics-overlay-test.S`, `tests/aex_spawn.S`, `tests/aex-blocking-input-parent.S`, `tests/aex-blocking-input-worker.S`, `tests/aex-blocking-ipc-parent.S`, `tests/aex-blocking-ipc-worker.S`, `tests/aex-ipc-init.S`, `tests/aex-ipc-service-server.S`, `tests/aex-ipc-service-client.S`, `tests/test_compositor.c`, `scripts/build.sh`, `scripts/test-qemu.sh`, `scripts/test-uefi.sh`, `scripts/test-blocking-input.sh`, `scripts/test-blocking-ipc.sh`, `scripts/test-ipc-service.sh`, `scripts/run-blocking-input-qemu.py`, `scripts/test-uefi-runtime-console.py`, `Makefile`: ABI cases and reproducible BIOS/UEFI QEMU scheduling, IPC services, keyboard/mouse focus, compositor, and framebuffer pixel/lifetime tests.
- `examples/init.S`, `scripts/test-user-session.sh`, `scripts/run-qemu.sh`, `scripts/test-qemu.sh`, `scripts/test-uefi.sh`, `Makefile`: sample AEX init program, BIOS user-session and fallback checks, and optional AFS image attachment for interactive QEMU launches.
- `README.md`, `docs/AFS_V1.md`, `docs/ARCHITECTURE.md`, `docs/DEVELOPMENT.md`, `docs/ROADMAP.md`, `docs/SERVICES.md`, `docs/STATUS.md`, `docs/SYSCALL_ABI.md`, `docs/assets/aether-uefi-runtime-console-qemu.png`, `docs/assets/aether-uefi-console-ansi-qemu.png`: boot flow, text console, tests, syscall contract, AEX IPC service channels, and filesystem authority limits.
- `userspace/include/aether.h`, `userspace/include/window_protocol.h`, `userspace/crt0.S`, `userspace/aex.ld`, `userspace/compositor_service.c`, `userspace/window_demo_client.c`, `scripts/build-aex-c.sh`, `scripts/test-uefi-user-compositor.py`, `examples/init.S`, `Makefile`, `README.md`, `docs/ARCHITECTURE.md`, `docs/DEVELOPMENT.md`, `docs/ROADMAP.md`, `docs/SERVICES.md`, `docs/STATUS.md`, `docs/SYSCALL_ABI.md`: freestanding AEX C support, versioned ring-3 window service, init/shell startup integration, UEFI QEMU acceptance test, roadmap, and implementation limits.
- `userspace/file_manager_client.c`, `userspace/include/window_ui.h`, `docs/USERSPACE_UI.md`, plus the init, test and project documentation: read-only AFS launch, reusable 3x5 text drawing, windowed file listing and selection, and verified file reads under OVMF/QEMU.
- `kernel/net_packet.c`, `kernel/net_packet.h`, `kernel/virtio_net.c`, `kernel/virtio_net.h`, `tests/test_net_packet.c`, `scripts/test-virtio-net.py`, `kernel/kernel.c`, `boot/boot.S`, and build/docs: Ethernet II/IPv4 parsing, legacy VirtIO-net RX/TX, an extended BIOS image slot, and QEMU socket-backend integration coverage.

## Known limits and next work

- Only `#UD`, `#DE`, `#PF`, and `#DF` paths were exercised; other exception vectors remain untested.
- OVMF `#PF`/`#DF` now report through the kernel handlers and the double-fault IST after the kernel switches to its own page tables. Other exception vectors and recovery behavior remain untested.
- IDT vector 32 handles PIT IRQ0, vector 33 handles PS/2 IRQ1, and vector 36 handles COM1 IRQ4 during normal AFS sessions. APIC, ACPI, storage interrupts, and physical AMD interrupt stability remain untested.
- No physical AMD hardware test, complete process-facing desktop or advanced ANSI attributes, or complete network protocol stack exists yet. The kernel exposes a bounded system-wide AEX process snapshot behind a delegable `SYSTEM_TASKS` capability, and the desktop terminal has a `ps` command. The desktop-image QEMU test now covers authorized listing and rejection of the query from a normal child; QEMU execution is pending because this build environment has no QEMU binary. The kernel has bounded Ethernet, IPv4, and IPv6 parsing and QEMU-tested VirtIO-net RX/TX; the Ring 3 control service covers stable SLAAC, neighbor discovery, DHCPv6, DNS, UDP and TCP with the specific limits in [NETWORKING.md](NETWORKING.md). Interactive and client-requested window resizing are implemented and covered in OVMF/QEMU. AEX tasks can create one kernel-owned GOP surface each; the kernel routes translated PS/2 keys and relative mouse packets to the foreground surface owner. The user-space compositor draws a pointer and title bars, supports title-bar dragging and interactive resizing, routes input to bounded windows using hit-testing and a focused owner, reports focus changes, and cleans up on client exit through the revoked-grant status query; the input event queue is limited. GOP text still draws directly to the framebuffer and may overwrite app pixels. The GOP boot console supports a static caret and only basic 16-color SGR foreground/background plus reset; the windowed terminal caret blinks. The PS/2 keyboard supports translated set-1 US input; the mouse driver negotiates four-byte wheel/side-button packets. Browser scrolling is verified over HTTP and HTTPS in UEFI QEMU; terminal history visibly changes under PageUp and PageDown in the desktop-image QEMU test. Physical mouse behavior remains untested. Extended keys, alternate layouts, absolute devices, and USB HID wheel support remain limited; USB boot keyboard and mouse reports have BIOS QEMU evidence, while physical USB support is untested. Hardware without an 8042 remains serial-only. GOP support is limited to 32-bit RGBX/BGRX framebuffers fully below 4 GiB; the runtime framebuffer shell is UEFI-only while BIOS remains VGA at boot and serial for AEX text. The kernel does not configure PAT/write-combining for framebuffer memory, so throughput and memory-type compatibility outside OVMF remain unverified. PIT preemption still occurs only while code runs at CPL3, not during ordinary kernel syscalls. The initial `init.aex` is trusted with global AFS rights; filename capabilities are limited to eight root-level names per task, do not support directories, and can be revoked across a child and its descendants with syscall 61. AFS calls are serialized by the kernel lock, with read-ahead available in the block driver, and storage has QEMU evidence but no real power-loss or physical-disk test. AEX has no arguments, runtime, or dynamic linking.
- NX is a boot requirement: CPUs without the CPUID NX bit are rejected. The allocator and VM manager are single-CPU and unsynchronized. Physical memory management stops at 4 GiB, while the kernel identity map covers 0–4 GiB. User regions are bounded to 32 entries and the kernel high arena to 16 entries; the kernel arena covers 64 MiB and also backs the heap. Kernel regions support read-only or read/write and remain NX; there is no general kernel executable allocator. `int 0x80` implements ABI v1 for built-in and AEX tasks. The scheduler is single-CPU and switches cooperatively on yield/wait/exit or preempts AEX tasks at PIT ticks while in user mode. IPC uses copied eight-message FIFOs capped at 64 bytes per message, with optional sender reporting and parent-granted sibling send capabilities. Each task can launch up to four direct children from AFS, and active handles are not reused during a boot. The optional user-space supervisor provides a registry for its managed services. BIOS collection caps at 64 entries and disables the allocator if truncated.
- The BIOS image reserves a 252 KiB slot for the embedded kernel. See the build output for the current binary size.
- VirtIO block and network support both legacy and modern PCI interfaces in QEMU. Block uses one queue with MSI-X completion and read-ahead, and network uses one RX/TX pair. Additional queues, asynchronous writes and physical storage remain open. Network RX uses MSI-X where available. Reset recovery is covered by the tests below.
- Neighbor reachability now uses REACHABLE, STALE, DELAY and PROBE states, with unicast retries, removal after failure, and trusted IPC confirmation of matching bindings. Host tests cover state transitions and advertisement flags. BIOS and UEFI QEMU tests cover delayed probes, confirmation, router discovery, stable SLAAC DAD retry and global neighbor resolution. RA timing values drive randomized reachable sampling and retransmit intervals.
- Router discovery now sends solicitations, validates advertisements, and tracks bounded router and prefix tables with lifetimes. IPC queries expose the learned data. `make ipv6-router-test`, `make virtio-net-test` and `make neighbor-qemu-test` passed, including BIOS and UEFI discovery. Autonomous prefixes now feed SLAAC with DAD, preferred/deprecated/invalid states and the two-hour lifetime rule. Host tests and BIOS/UEFI QEMU checks cover global echo, duplicate rejection and address queries.
- Route and source selection are now available through IPC. The service resolves global neighbors covered by an on-link prefix. Host tests cover expiry and source preference, and BIOS/UEFI QEMU tests cover direct and routed queries and global neighbor resolution. Source selection implements a subset of RFC 6724.
- IPv6 UDP endpoints now bind ports and exchange datagrams over IPC, using route selection and neighbor resolution. Host codec tests and BIOS/UEFI QEMU tests cover checksum rejection, bidirectional delivery and 1232-byte payload fragmentation. DHCPv6 IA_NA and O-only information flows pass BIOS/UEFI QEMU tests with DAD, DNS/search configuration, T1 renewal and T2 rebinding.
- Next: continue transport protocols and expand network integration; benchmark large-window drag/redraw cost and tune the damage merge threshold if needed; build settings and a text editor on the documented client API. Broaden keyboard support beyond translated set-1 US ASCII. Add other device interrupts only with device-specific QEMU coverage; keep unrelated IRQs masked.

## Repository

Source is tracked at [github.com/root465-lipcripto/AETHER-OS](https://github.com/root465-lipcripto/AETHER-OS). The repository is private while development continues; no installable release or physical AMD validation is claimed.

## 2026-12-16 — Queued IPv6 UDP

The network service supports up to 1232-byte UDP payloads through bounded
per-task staging and a one-datagram receive slot. The original 40-byte
interface remains available. Host tests cover ownership, staging, expiry,
cancellation and queue reuse. BIOS and UEFI QEMU tests exchange complete
1232-byte datagrams with an independent peer and reject corrupt checksums.

The service has eight bindings, drops queued arrivals when the slot is full,
and does not support IPv6 fragment reassembly or full socket semantics.
Physical network hardware remains unverified.

## 2026-12-16 — DNS AAAA resolution

A user-space resolver builds and validates DNS queries over the queued IPv6
UDP interface. It follows bounded CNAME chains, returns AAAA addresses and
TTL, checks the sender and transaction, and closes its binding after success
or timeout. Host tests cover malformed names, compression, truncation,
negative answers and alias loops. BIOS and UEFI QEMU tests use an independent
peer to exercise mismatched replies, compressed answers and timeout.

At that milestone the caller configured the server, port and transaction ID;
automatic discovery, cache, DNSSEC, EDNS, TCP fallback and entropy-backed
selection were still open. Discovery, cache, TCP fallback and entropy-backed
selection have since been implemented; DNSSEC and IPv4 DNS transport remain
open.

## 2026-12-29 — DNS EDNS(0) and TCP IPC verified

DNS queries now advertise an EDNS(0) UDP payload of 1232 bytes. The parser
validates OPT placement and ownership, rejects duplicate OPT records and
unsupported EDNS versions, bounds every option TLV and reports extended
response codes. Replies without OPT remain accepted. TCP fallback currently
sends a query without OPT because EDNS's payload-size advertisement applies
to UDP.

`make test` passed, including host DNS parser tests for valid and malformed
OPT records, plus the TCP service response-shape test. `make tcp-qemu-test`,
`make ipv4-udp-qemu-test` and `make dns-qemu-test` passed with BIOS and UEFI
firmware. DNS integration checks the EDNS query, strips OPT for TCP fallback,
and covers a split length prefix, a response larger than UDP capacity, a
transaction mismatch and a short response. The desktop image QEMU test also
passed its UEFI hover, launch, taskbar and window checks.

The QEMU tests exposed an IPC opcode collision: IPv4 UDP BIND and TCP WRITE
both used opcode 41, so the shared IPv6 control service intercepted TCP writes
as UDP commands. IPv4 UDP IPC now occupies opcodes 57–64, outside TCP's 35–55
range. Fixed response lengths and the distinct `AETHER_TCP_NO_STREAM` status
remain covered by `make tcp-service-test`. These results validate QEMU only;
physical AMD hardware and physical network devices remain untested.

## 2026-12-29 — xHCI controller capability discovery

The kernel now finds PCI class 0c:03:30 controllers, probes and restores BAR0,
enables memory decoding without bus mastering, maps the MMIO range and reads
xHCI capability registers with aligned 32-bit accesses. Bounds checks cover
the operational, runtime and full doorbell regions against the BAR size.
`make xhci-test` exercises valid and malformed register layouts.

`make xhci-qemu-test` passed with `qemu-xhci`, `usb-kbd` and `usb-mouse`
attached under BIOS and UEFI. The UEFI xHCI BAR was above 4 GiB, exercising the
kernel's high-MMIO mapping. This verifies controller discovery and capability
parsing only: AETHER does not yet reset/start xHCI, enumerate USB devices or
receive USB HID input. The next hardware step remains transfer-ring setup and
HID enumeration; physical AMD USB behavior is untested.

## 2026-12-29 — Read-only xHCI root-port inventory

Startup now reads each xHCI root-port status register after bounded BAR and
port-array validation. It reports attached ports, enable state, speed code and
overcurrent state without writing PortSC or enabling bus mastering. Host tests
cover status decoding and invalid/truncated port access. BIOS and UEFI QEMU
acceptance attaches a USB keyboard and mouse and requires at least one
connected root port; this still does not validate HID reports or physical USB
hardware. Verification: `make xhci-test` and `make xhci-qemu-test`.

## 2026-12-16 — Router-advertised DNS

The IPv6 control service maintains an ordered list of up to eight RDNSS
addresses with independent lifetimes. The automatic DNS helper retrieves
the list through IPC and tries the next server after timeout or transport
failure. Host tests cover option validation, refresh, withdrawal, expiry
and capacity. BIOS and UEFI QEMU tests advertise two servers and verify
failover from a silent first server to a responding second server.

DHCPv6, authenticated advertisements and multi-interface scope tracking remain unimplemented. DNS query IDs and local ports still come
from the caller.

## 2026-12-16 — DNS search suffixes

The IPv6 service stores up to six DNSSL suffixes with independent lifetimes.
The resolver expands single-label names in advertised order and falls back
to the bare name after negative answers. Search-list reads include a
generation number to detect changes during a multi-chunk read.

Host tests cover malformed options, refresh, withdrawal, expiry and capacity.
BIOS and UEFI QEMU tests check short-name resolution, long suffix reads,
generation rejection, DNS server failover and timeout. DNSSL support is
limited to the ASCII hostname syntax accepted by the resolver.

## 2026-12-16 — TCP over IPv6

The network service now exposes four bounded TCP connections or listeners
through IPC. The stream engine handles handshakes, in-order delivery,
partial acknowledgements, retransmission timers, receive windows and
orderly close. The service shares the existing IPv6 routing and neighbor
cache. `make network-service` builds a reusable AEX service image.

Host tests cover framing, checksum validation, state transitions, active and
simultaneous open, sequence wraparound, partial ACKs, zero windows, ECN
feedback and timeouts. BIOS and UEFI QEMU tests use an independent peer for
active, passive and simultaneous-open connections, CE/ECE/CWR, SACK recovery,
retransmission, and FIN/ACK closure. The sender supports a bounded eight
segment flight. Full TCP conformance and physical network hardware remain
unverified. The service image is built separately and installed in the test
AFS image by the harness.

## 2026-12-16 — Hardware randomness for TCP and DNS

The kernel now exposes a bounded RDRAND syscall with CPUID detection,
explicit failure results and no partial writes to user buffers. TCP generates
initial sequence numbers from a service-held SipHash key, connection tuple,
clock and counter. The system DNS helper selects a random transaction ID and
ephemeral port, retrying binding collisions.

Host checks cover SipHash reference vectors and hardware sampling. BIOS and
UEFI QEMU tests exercise the syscall and TCP policy with RDRAND both enabled
and disabled. TCP and DNS integration tests exercise the updated interfaces
with an independent IPv6 peer.

The implementation trusts the CPU or hypervisor random source. It has no
software entropy pool or independent health tests. Physical AMD hardware
remains unverified.

## 2026-12-16 — Bounded DNS cache

An optional caller-owned cache stores up to eight positive AAAA results
per instance. Keys include the canonical name and server address. Entries
expire using the response TTL and the system clock. Negative answers and
zero-TTL results are not stored.

Host tests cover expiry, case normalization, server isolation, replacement
and clock wrap. BIOS and UEFI QEMU tests resolve a name through the network
and repeat it with different capitalization without another DNS response.
Automatic search and RDNSS helpers remain uncached.

## 2026-12-16 — DNS over TCP and TIME-WAIT retention

The resolver retries validated truncated UDP replies over TCP. It reads the
two-byte length prefix and supports messages up to 65,535 bytes using a
per-process workspace. Automatic and cached resolution use this fallback.
The explicit UDP API remains available for callers that need UDP only.

Released closing streams can finish in the network service. Released
TIME-WAIT connections use a separate 32-entry table and retain their ports
for 120 seconds. Duplicate FINs are acknowledged and restart the timer.

Host tests cover maximum-length DNS messages and duplicate FINs. BIOS and
UEFI QEMU tests cover split length prefixes, replies larger than the UDP limit,
invalid lengths, mismatched transaction IDs, repeated active closes and
duplicate FIN acknowledgement. TCP still has bounded stream and TIME-WAIT
capacity, and the resolver is not reentrant within one process.

## 2026-12-16 — TCP receive reassembly

TCP streams retain out-of-order data within the 2048-byte receive window.
A bitmap tracks received bytes, and the first accepted bytes win on overlap.
FIN is held until all preceding bytes arrive. Duplicate data is trimmed and
the cumulative ACK reports the next missing sequence number.

Host tests cover sequence wrap, overlapping segments, an early FIN, a full
window, window reopening and duplicate prefixes. BIOS and UEFI QEMU tests
deliver the tail of a response before its beginning and verify application
delivery. At this milestone the sender permitted one outstanding segment.

## 2026-12-16 — TCP congestion control

The sender now tracks up to eight outstanding segments and queues up to
8192 bytes. It grows the congestion window during slow start and avoidance,
retransmits on three duplicate ACKs, handles partial ACKs during recovery,
and reduces the window on timeout or after an idle period.
Zero-window persistence uses bounded exponential probe intervals.

Host tests cover window growth, loss recovery, timeout backoff, idle restart
and stale window updates. BIOS and UEFI QEMU tests transfer 1500 bytes to an
independent peer that drops a segment and sends duplicate ACKs. Window
scaling and a full TCP conformance suite remain open.

## 2026-12-16 — TCP selective acknowledgements

The transport negotiates SACK during the handshake and reports up to four
out-of-order receive ranges. A bounded sender scoreboard tracks selectively
acknowledged bytes and skips them during fast recovery. Timeout recovery
clears the scoreboard to allow retransmission after receiver reneging.

Host tests cover option framing, malformed options, sequence wraparound,
multiple holes and timeout recovery. The QEMU TCP peer checks the gap report
and supplies SACK blocks during a deliberately interrupted bulk transfer.
The receiver also emits one RFC 2883 DSACK range for the first duplicate run
in an acknowledged segment, covering bytes below the cumulative ACK and
overlaps with queued out-of-order data. Host tests cover both forms and
sequence wraparound. The independent BIOS/UEFI QEMU peer checks the DSACK-first
block order and the following containing SACK range for duplicate out-of-order
data, plus a DSACK block below the cumulative ACK. The full RFC 6675 pipe
algorithm and broader TCP conformance remain open.

## 2026-12-16 — TCP window scaling

TCP now negotiates Window Scale in SYN and SYN-ACK. The local shift is zero
for the 2048-byte receive buffer. Established connections apply the peer's
shift to incoming window fields, with a maximum shift of 14. Handshake
windows remain unscaled. Host tests cover negotiation, fallback, zero
windows and the maximum shift. The QEMU bulk peer advertises a small
unscaled window and a nonzero shift during loss recovery.

## 2026-12-16 — TCP timestamps and PAWS

TCP negotiates timestamps in the handshake and echoes the recent value
associated with the last acknowledged sequence. PAWS checks timestamps on
arrival, and expires saved values after 24 days. Valid timestamp echoes
provide RTT samples. TIME-WAIT retains timestamp state for duplicate FINs.

Host tests cover timestamp framing, sequence and timestamp wraparound,
out-of-order data, stale and missing timestamps, idle expiry and negotiation
fallback. The QEMU peer checks timestamp echo, stale-data rejection and
duplicate FIN acknowledgements after the connection has been released.

## 2026-12-17 — HTTP client over IPv6

AEX applications can issue a bounded HTTP/1.1 GET through the TCP service.
The incremental parser handles fixed-length, chunked and close-delimited
responses. It rejects conflicting framing and enforces caller buffer limits.
The TCP service dispatcher now accepts abort requests, allowing failed
exchanges to release their slots.

Host tests cover fragmented input, malformed messages and request validation.
BIOS and UEFI QEMU tests check an independent peer, out-of-order delivery,
chunked and fixed responses, invalid framing, size limits and timeout cleanup.
The plain HTTP client uses a resolved IPv6 address. The browser also provides
an authenticated HTTPS transport as described in [TLS protocol components](TLS_PROTOCOL.md).
Redirects and connection reuse remain unimplemented. See [HTTP.md](HTTP.md).

## 2026-12-17 — Windowed text editor

The shell now supports `edit FILE`. Init delegates read/write rights for the
selected AFS name and connects the editor to the compositor. The editor handles
ASCII insertion, deletion, navigation, scrolling, save and discard confirmation.
The buffer preserves consistent LF or CRLF endings and rejects binary data and
files exceeding its 4,096-byte normalized capacity.

`make test` includes host tests for the editor buffer. The OVMF/QEMU compositor
test launches the editor, modifies an existing file, creates a new one, verifies
both saves through `cat`, and checks that discarded changes remain unsaved.
The framebuffer console now yields its display while a graphics surface is
visible. Serial output continues without overwriting window pixels, and the
console restarts when the last surface is removed. The compositor test checks
the editor cursor in the GOP framebuffer after the ready message.
The BIOS keyboard test waits for the shell prompt before injecting keys, which
avoids losing the first key during init startup.
Physical hardware has not been tested. Settings and broader text support remain
open work. See [EDITOR.md](EDITOR.md).

## 2026-12-17 — Desktop settings and hover icons

The compositor renders three original placeholder icons behind windows. Hover
changes their frame using the kernel clock, and leaving restores the resting
image. The settings window controls three desktop colors and reduced motion.
Settings persist in `desktop.cfg` and are read at compositor startup. Init
registers the settings task for live changes and delegates only the required
file capabilities.

`make desktop-test` covers configuration and icon rendering. The OVMF/QEMU
compositor test checks hover frames, restoration, denied changes from an ordinary
client, live settings, AFS persistence, and reduced motion after reboot.
The original hover-only illustrations now also open Files, Settings, and Editor
on a left click. Init validates the compositor's launch request, reaps exited
children, and grants the selected application its required file permissions.
The interruptible console read defers requests while a line is partly typed.
The OVMF/QEMU restart test clicks and closes all three applications after
submitting a partially typed command. This is emulated input and display evidence.
See [DESKTOP.md](DESKTOP.md).

## 2026-12-17 — Service supervision and AEX arguments

The optional [service supervisor](SERVICES.md) starts up to four configured
children, delegates selected read/network rights, tracks their state, and
supports manual stop, start, restart and shutdown. Retry policies use bounded
exponential delays and a persistent 4096-byte lifecycle log. The shell can
query the supervisor and boot it again after shutdown and reaping.

The kernel now copies bounded AEX arguments into the new task's stack and
provides a timed wait for IPC or child exit. Existing creation calls retain
their previous argument-free behavior. The supervisor's control channel is
restricted to its parent. Service output remains on the console.

`make services-qemu-test` checks the parser, argument bounds, authority
checks, restart policies and exhaustion, manual controls, and log persistence
across BIOS QEMU boots. It includes a ring-3 argument and wait-event probe.
Physical hardware remains untested. The following checkpoint adds named
service discovery within the supervisor.

## 2026-12-17 — Named service connections

The supervisor now reads an optional `supervisor.acl` and brokers named
discovery and bidirectional IPC connections for explicitly authorized services.
Lookup alone grants no send permission. Disconnect, stop, and exit remove
the grants. The kernel supports revoking explicit sibling grants owned by the
caller. The supervisor retries replies while the recipient mailbox is busy.

The BIOS QEMU service test checks unauthorized lookup, lack of send authority
after lookup, communication in both directions, denied revocation by a child,
disconnect, and reconnection after a server restart. The registry is limited to
the four services managed by one supervisor. Physical hardware remains untested.

## 2026-12-17 — IPC queues and UDP receive buffering

Each task now has an eight-message FIFO with a 64-byte message limit.
The nonblocking send returns `-EAGAIN` on a full queue. The blocking send
sleeps and retries after space, revocation, or receiver exit. Receive keeps
an oversized message queued and reports the original sender when requested.
The window-client helper uses blocking send to avoid polling for space.

Queued UDP bindings retain four complete datagrams in arrival order and drop
new arrivals when full. Host tests cover FIFO wraparound, overflow and release.
The QEMU IPC test covers full queues, wakeup, sender identity, revocation and
receiver exit. Physical hardware remains untested.

The combined regression run passed host tests, BIOS IPC queue and service tests,
BIOS/UEFI UDP, DNS and TCP tests, and the OVMF compositor input and pixel tests.
Desktop tests also compare every icon pixel across frames to verify that
unhovered icons remain unchanged.

## 2026-12-17 — ACPI hardware discovery

Boot-info v3 carries the UEFI ACPI root pointer. BIOS searches the EBDA and
legacy ROM area. The kernel validates RSDP, the root table and MADT checksums,
then retains bounded local APIC/x2APIC processor, I/O APIC and interrupt
override records. Firmware reads are limited to the direct map and declared
firmware ranges. BIOS reserved E820 ranges are accepted for firmware-provided
table pointers because SeaBIOS places ACPI tables there.

`make acpi-test` covers synthetic RSDT/XSDT and malformed tables.
`make acpi-qemu-test` checks BIOS and UEFI with four virtual processors.
The scheduler uses one CPU. The following checkpoint adds a local APIC timer.
ACPI AML and physical hardware validation remain open.

## 2026-12-17 — Local APIC timer

The bootstrap CPU now uses a periodic xAPIC timer when the CPUID features,
APIC base, ACPI address and memory attributes agree. Three PIT channel 2
samples calibrate the 100 Hz target. The driver checks that the timer counts
before masking PIC IRQ0. Unsupported or failed initialization keeps the
legacy PIT/PIC path. The kernel can also be built with `AETHER_FORCE_PIC=1`.

`make lapic-qemu-test` verifies CPU-bound preemption with LAPIC and forced
PIC fallback under BIOS and UEFI, plus the CPUID-disabled APIC path under BIOS.
The full host suite, blocking input, IPC queue and UEFI compositor tests passed.
x2APIC, I/O APIC routing, secondary CPU startup and physical AMD hardware
remain unverified or unimplemented. The PIC fallback requires legacy
interrupt routing to be available in firmware.

## 2026-12-17 — I/O APIC routing

The kernel can route keyboard, COM1 and optional PS/2 mouse interrupts to
the bootstrap CPU through the I/O APIC. It uses MADT source overrides and
checks the controller ranges and redirection entries. Unused ordinary routes
are masked while firmware NMI/SMI/INIT entries are preserved. Programming
failures restore modified entries, and a failed restoration halts the kernel.

`make ioapic-test` exercises routing and injected write failures.
`make ioapic-qemu-test` checks BIOS/UEFI routing, serial input, QMP keyboard
and mouse input, and the legacy PIC fallback. See [IOAPIC.md](IOAPIC.md)
for limits and firmware requirements.

## 2026-12-17 — Secondary processor startup

Boot-info v4 adds a firmware-reserved low-memory startup area. BIOS selects
usable E820 pages and UEFI reserves them before ExitBootServices. The kernel
starts enabled secondary processors through xAPIC INIT and STARTUP IPIs.
Each AP establishes a private GDT, TSS, kernel stack and IST stack, verifies
an IST switch, and receives periodic local timer interrupts. A bounded mailbox
runs independent kernel text checksums on the APs and verifies them on the
bootstrap CPU.

The [SMP verification](SMP.md) boots BIOS and UEFI with 1, 2, 4 and 8 virtual
CPUs. Four-CPU runs also verify user-task preemption on the bootstrap CPU
while secondary timers are active. APs execute bounded kernel work and idle
between jobs.
Synchronized scheduling, TLB shootdowns and physical AMD testing remain open.

## 2026-12-17 — VirtIO device recovery

Block and network drivers reset the device before releasing queues after
a timeout or invalid completion. A reset that is not acknowledged quarantines
the device and its buffers. Block I/O uses a permanent kernel bounce buffer.
AFS remounts revalidate the journal before allowing writes. Network syscalls
can reinitialize a stopped device on the next request.

The recovery QEMU test injects an unobserved completion and checks subsequent
I/O under BIOS and UEFI for legacy, transitional and modern PCI interfaces.
Physical reset failures and power interruption remain unverified.

## 2026-12-17 — Expanded BIOS kernel payload

Stage 1 reads eight bounded 64-sector EDD transfers into low memory.
The kernel slot grows from 96 KiB to 252 KiB. A QEMU fixture boots a
246,884-byte kernel and rejects corruption past 128 KiB and at the end of the image. The payload ends
at 0x48000, below the stage-2 stack. Physical firmware remains untested.

## 2026-12-17 — VirtIO network MSI-X

Modern and transitional VirtIO-net devices can deliver RX notifications
through MSI-X to the bootstrap xAPIC. The kernel wakes network waiters and
the IPv6 service uses a bounded wait. Legacy and non-MSI-X devices use a
one-tick polling fallback. Network TX and foreground block requests remain synchronous.

The MSI-X QEMU test checks actual interrupt delivery and task wakeup on
BIOS and UEFI with one and four CPUs. It also checks devices without MSI-X,
reinitialization after a simulated driver timeout, and polling fallback
after a simulated vector-assignment rejection. Physical devices and
interrupt remapping remain unverified.

## 2026-12-28 — Lower idle wake rate for the IPv6 service

The IPv6 service now requests a 100 ms `NET_WAIT` deadline while waiting for
frames or progressing duplicate-address detection. Modern and transitional
VirtIO RX interrupts still wake it immediately through MSI-X, so protocol
timers retain their cadence without polling the receive queue 100 times per
second. Legacy and non-MSI-X devices continue to use the kernel's one-tick
fallback. TX remains synchronous. BIOS and UEFI QEMU tests cover interrupt
wakeups, fallback behavior, and network service exchanges; no physical NIC was
tested.

## 2026-12-28 — TCP MSS follows the IPv6 interface MTU

TCP streams now choose their local MSS from the current validated interface
MTU: 1220 bytes at IPv6's 1280-byte minimum and up to 1440 bytes at a
1500-byte MTU. Data packets reserve space for SACK and timestamp options.
Active streams pick up a changed Router Advertisement MTU, and timeout
retransmissions are segmented again to fit the new bound. Host tests cover
both MTUs and a reduction with outstanding data. `make tcp-stream-test
ipv6-tcp-test tcp-qemu-test http-qemu-test dns-qemu-test` passed; the QEMU
TCP peer explicitly checks the 1220-byte MSS after a 1280-byte advertisement,
and HTTP/DNS passed at the default 1500-byte MTU in BIOS and UEFI. Path MTU
learning from ICMPv6 Packet Too Big remains unimplemented; no physical NIC was
tested.

## 2026-12-17 — VirtIO block read-ahead

AFS now transfers each 4 KiB block in one VirtIO request. A read of a
file can submit the next block in its extent and return while that request
is outstanding. Modern and transitional devices collect the completion
through MSI-X when available. The driver retains one cached block and
invalidates it before writes and flushes. Legacy and non-MSI-X devices
collect the result on the next operation by polling.

`make virtio-prefetch-qemu-test` checks cache reuse and file replacement
with BIOS and UEFI, four virtual CPUs, and four device configurations.
The MSI-X cases require a real completion interrupt. AFS calls remain
serialized and foreground I/O still waits under the kernel lock. Physical
storage and power-loss behavior remain untested.

## 2026-12-17 — Task-local storage waits

Ring-3 AFS reads now suspend their calling task while data blocks are in
flight. The kernel retains a validated extent and destination, then resumes
the syscall after MSI-X completion or a timer poll. One owned read slot is
shared by competing tasks. A filesystem generation change returns EAGAIN,
which may leave a prefix in the destination. Terminating a reader releases
its slot and resets the device if DMA is still pending.

`make storage-wait-qemu-test` covers normal and artificially delayed
completion on BIOS and UEFI with one and four CPUs. It checks actual MSI-X
wakeups, polling fallback, independent task execution, competing readers,
write invalidation and cancellation. Metadata lookups, writes, flushes
and kernel-only reads still hold the kernel lock while waiting. Physical
devices remain untested.

## 2026-12-17 — Boot failure records

BIOS and UEFI loaders now emit stable hexadecimal failure codes to the
console and QEMU debug port. BIOS disk, CPU, header and checksum failures and
UEFI header, checksum, empty and missing files were checked in QEMU. The
UEFI build also corrects signed section relocation addends when converting
ELF objects to PE. Allocation, memory-map and exit failure codes have not been
tested with injected firmware failures. See [Boot failure records](BOOT_FAILURES.md).

## 2026-12-17 — Task-local AFS data writes

Ring-3 writes now snapshot their input and suspend the calling task during
data-block writes and the first flush. A single transaction serializes
competing AFS calls and executable loads. Cancellation before journal
publication preserves the old file. Journal staging, publication and
metadata lookups still use synchronous I/O under the kernel lock.

`make storage-writes-qemu-test` passed 28 BIOS/UEFI configurations.
It checks normal writes through the 64 KiB limit, truncation, delayed
completion, competing writers and readers, cancellation, injected I/O
failure and retry. The host validates the resulting AFS images and file
contents. Physical storage and power interruption remain untested.

## 2026-12-17 — Task-local AFS journal publication

Journal payloads, prepared headers, home metadata and clean headers now use
task-local I/O waits with ordered flushes. If the caller exits after the
prepared header may have reached storage, the kernel finishes the transaction.
An error during publication requires a remount and journal recovery before
the next filesystem operation. A failed write can have committed.

The journal test suite passed 48 injected phase failures, 16 caller cancellations
during publication, two damaged-primary recovery cases, eight abrupt QEMU
process terminations and two last-task-exit cases across the tested BIOS and
UEFI configurations. The resulting images and file contents were checked on
the host. QEMU termination models an emulator crash. Physical power loss and
real AMD hardware remain untested. Metadata lookup and staging reads still
wait under the kernel lock.

## 2026-12-17 — Resident AFS directory and inode metadata

Mount now loads the bounded root directory and inode table into kernel memory.
Lookups, listing, extent validation and write staging use these copies without
issuing metadata reads. Journal completion publishes updated copies together
with the allocation bitmap. Recovery rebuilds the cache from disk.

The counted file-backed device test covers updates across inode-table blocks,
cache visibility and remount. QEMU regression results are recorded in the
storage and journal test suites. The cache reserves up to 512 KiB for inodes
and 4 KiB for the directory. Mount and recovery still wait for device I/O.
The mounted disk requires exclusive ownership.

## 2026-12-17 — CPU identification and baseline

The kernel now decodes CPUID into a bounded processor description and checks
the required x86-64 features before starting the FPU. Boot logs include
family, model, stepping, feature mask, address widths and topology source.
Synthetic fixtures cover AMD TopologyExtensions and invalid topology.
BIOS and UEFI QEMU boots cover EPYC-v4 and Nehalem, with a separate
missing-NX rejection test. The available TCG build uses the standard
extended topology fallback for EPYC. Physical AMD validation remains open.

## 2026-12-17 — NVMe PCIe block storage

AFS now uses a common block interface with VirtIO and NVMe backends. The
NVMe driver identifies the controller and namespace, creates bounded queues,
and supports reads, writes and flushes with owned DMA buffers. The timer polls
completions. A failed controller reset quarantines DMA memory.

BIOS and UEFI QEMU tests cover 512-byte and 4 KiB namespaces, file replacement,
readback, reboot and host-side image checks. They also exercise controller
reset and journal recovery after injected failures. Physical NVMe, IOMMU
configuration and power-loss behavior remain unverified. See [NVMe storage](NVME.md).
Recovery also checks the original controller and namespace identity before
reopening the I/O queues.


## 2026-12-17 — GPT partition volumes

The block layer can select a single AFS partition from a validated GPT and
bounds all I/O to that partition. Recovery revalidates the selected layout
and IDs. Raw AFS images remain supported. Host tests cover malformed tables
and QEMU tests cover BIOS and UEFI with VirtIO and NVMe. See
[GPT volumes](GPT.md) for supported layouts and remaining limitations.


## 2026-12-17 — UEFI system disk

A GPT image now combines the EFI system partition and the desktop AFS volume.
The UEFI loader passes the ESP identity to the kernel, which probes supported
storage controllers and rejects ambiguous matches. QEMU tests boot the desktop
from the same disk and check writes, remounts, unrelated disks and damaged boot
files. See [System disk](SYSTEM_DISK.md) for limits and build instructions.
The system image can also be built with 4 KiB logical sectors. OVMF boots
that image from NVMe and verifies AFS persistence in QEMU.

## 2026-12-17 — BIOS GPT boot and VBE graphics

The 512-byte GPT system disk now boots through BIOS and UEFI. BIOS stage 1.5 validates both GPT copies and passes the disk identity to the kernel. VBE supplies a validated linear framebuffer when a supported mode is available. QEMU tests exercise VirtIO and NVMe boot, persistent AFS writes and remount, unrelated and duplicate disks, damaged GPT tables, and desktop hover and application interaction. The 4 KiB image remains UEFI-only. See [System disk](SYSTEM_DISK.md) for limits and commands.

## 2026-12-17 — Desktop keyboard shortcuts and window focus

The foreground desktop accepts F1 for Files, F2 for Settings and F3 for Editor.
New windows receive focus and closing them restores the topmost remaining window.
PS/2 function keys are delivered as bounded non-ASCII values to the graphical
input owner. They are ignored by the console input path. BIOS and UEFI QEMU
tests exercise shortcuts, mouse launches, overlapping windows and focus
restoration. Icon animation remains tied to pointer hover.

## 2026-12-17 — File previews

Files now displays paged ASCII and hexadecimal previews of root files through
its existing read-only AFS capability. The preview reports byte offsets and
supports keyboard and mouse navigation. Host tests cover formatting and byte
consumption. The compositor QEMU test checks text pixels and binary page
restoration. See [Files](FILE_MANAGER.md) for controls and limits.

## 2026-12-21 — Fullscreen desktop and taskbar

The default desktop uses the supplied iceberg wallpaper, indexed to 256
colors. Files, Settings and Editor have new original hover animations.
The taskbar opens a launcher, switches between windows and shows UTC time.
Window titles are set by their owners. The fullscreen surface scales to
the firmware framebuffer and presents damaged rectangles directly when
it is the only visible surface. Window buffers now use guarded mappings.

The host suite, OVMF compositor and imported-art tests passed. QEMU
desktop checks passed with the EPYC-v4 profile through BIOS/VBE and
UEFI/GOP on the GPT disk. Browser and file rename/delete regressions
also passed. Screenshots in [Desktop](DESKTOP.md) come from QEMU.
Physical display and input compatibility remain unverified. The supplied
wallpaper's redistribution rights have not been verified.


## 2026-12-21 — Web desktop entry

A fourth original icon opens AETHER Web from the desktop and launcher.
F4 opens the same application. The launcher continues to delegate through
the shell's fixed browser launch path. The wallpaper importer can reproduce
the checked-in crop from the supplied source image.

## 2026-12-22 — Native terminal

The desktop now launches a minimal terminal from its icon, the launcher or
F5. The client provides line editing, history, scrollback, AFS commands and
root-level AEX execution with captured console output. The compositor supports
bounded buffered text requests and repaints window titles when they change.

The host suite passed. QEMU with the EPYC-v4 profile exercised the terminal
from the GPT system disk through both UEFI/GOP and BIOS/VBE, including
directory creation, child output and window controls. The screenshot in
[Terminal](TERMINAL.md) comes from QEMU. Physical AMD hardware remains
untested. Interactive child input, pipes and redirection were added in subsequent milestones.

## 2026-12-22 — Interactive AEX input

Captured tasks now receive input through a bounded, parent-owned queue.
The terminal supports line editing, submission and EOF while a child runs.
The included `readline` example exercises the console-read ABI. QEMU desktop
checks cover edited input, EOF and the rendered child response. Raw input,
password masking and inherited thread streams remain open.

## 2026-12-22 — Streaming terminal pipelines and AETHER Arcade

The terminal connects up to four stages with bounded byte queues and
supports file input, replacement and append. Pipeline output is committed
to AFS after successful completion. The native `stream` utility exercises
output backpressure and byte-oriented input.

The desktop includes a Games icon, launcher entry and F6 shortcut for
AETHER Arcade. Vector Drive, Sky Runner and Pulse Grid share a deterministic
simulation and a graphical window client. The collection supports keyboard
and pointer controls, pause, restart and focus-based pausing.

The host suite and GPT system-disk desktop tests cover the new components.
The desktop tests use an EPYC-v4 QEMU CPU profile with BIOS/VBE and
UEFI/GOP. They exercise the three games through keyboard input, the launcher,
terminal pipelines and file redirection. The [Arcade](ARCADE.md) screenshot
was captured in QEMU. Physical AMD hardware remains untested.

## 2026-12-22 — Interactive browser forms

AETHER Web renders bounded text fields, checkboxes and submit buttons.
GET submissions include supported successful controls and validate required
fields. The browser supports keyboard focus and editing, pointer activation
and local file navigation with query strings. POST and additional form
control types remain open.

Host tests cover encoding, validation, Unicode editing, limits and hit
testing. The UEFI QEMU browser tests submit forms to independent IPv6 HTTP
and HTTPS peers and verify the received request. Physical hardware remains
untested.

## 2026-12-27 — Radio groups and browser network worker

The HTML form model now supports mutually exclusive radio groups, last-checked
initial selection, required-group validation, arrow-key selection, layout and
successful-control GET encoding. Host HTML/form tests pass. The browser starts
its network child while local pages render; the child receives only the network
right plus read access to `ipv6-iid.key`, and the desktop image does not start a
second consumer for the shared NIC receive queue.

The browser QEMU fixture derives local and link-local peer addresses from the
same stable-IID test key as the guest. Radio GET submission, DNS and HTTP passed
in UEFI QEMU, and the TLS form flow passed in UEFI QEMU with the independent
test CA. This verifies the emulator fixtures only; physical AMD hardware
remains untested.

## 2026-12-27 — HTTP response Location support and browser redirects

The HTTP/1.1 response parser now captures a single bounded `Location` header
and rejects duplicates or oversized values. The browser follows 301, 302,
303, 307 and 308 GET responses with a five-hop limit, relative-reference
resolution and fragment inheritance. Host HTTP, HTML and URL tests pass. UEFI
QEMU tests with independent IPv6 HTTP and TLS 1.3 peers verify a relative 302
redirect, the second request to `/page`, and rendering of the final document.
The fixture handles cached neighbor state and a repeated DNS query. Host URL
tests also verify fragment inheritance, explicit-fragment replacement, allowed
redirect statuses, empty destinations and rejection of a sixth hop. No
physical AMD hardware was used.

## 2026-12-27 — Desktop IID first-boot provisioning

The desktop image ships a zero-filled `ipv6-iid.key` placeholder. The service
supervisor now checks it at startup and replaces it with 32 bytes from the
kernel random syscall, then reads the file back and compares all bytes. A
present malformed key, storage failure or failed readback stops supervisor
startup. If a managed service requires the key, unavailable randomness also
stops startup; otherwise unrelated desktop services can continue and the
network service rejects the zero placeholder.

QEMU with the AMD EPYC-v4 profile booted a disposable GPT disk, confirmed a
nonzero first-boot key in its AFS partition, rebooted the same disk and
confirmed all 32 bytes were unchanged. `make services-qemu-test
services-uefi-qemu-test` passed configurations with and without the optional
key. A separate BIOS QEMU run with the `qemu64` CPU profile, which lacks
RDRAND, confirmed that the supervisor continues with unrelated services and
leaves the zero placeholder unchanged. `make system-disk-qemu-test
bios-system-disk-qemu-test` passed desktop interaction, storage identity,
persistence and damaged-image rejection over UEFI and BIOS. Networking stays
fail-closed while the key remains zero. This is QEMU evidence, not physical AMD
validation.

## 2026-12-27 — TCP closed-port resets

The TCP service now queues bounded stateless RST responses for unmatched
non-RST segments. ACK-bearing input copies its ACK into the reset sequence;
other input receives an RST|ACK acknowledging sequence plus payload, SYN and
FIN length. It ignores incoming RSTs to prevent reset loops and resolves the
peer's next hop before transmitting.

`make ipv6-tcp-test tcp-stream-test tcp-qemu-test` passed. The independent
IPv6 QEMU peer checked both reset forms over BIOS and UEFI alongside active,
passive and simultaneous-open connections, ECN, retransmission, SACK recovery
and close. Expanded cases verify SYN and FIN sequence-space accounting when
payload is present and verify that incoming RSTs do not trigger reset loops.
URG handling, path-MTU discovery and full TCP conformance remain open. No
physical NIC was used.

## 2026-12-28 — TCP receive urgent markers

The IPv6 TCP codec now retains the 16-bit urgent pointer and the stream tracks
the marker as an absolute sequence boundary. The TCP service exposes a bounded
query returning the marker offset from the first unread byte, including when
the boundary is ahead of currently contiguous data. The user service can also
append urgent data; the send stream computes the pointer for split segments and
retransmissions, then clears it after acknowledgement. A ring-3 client and an
independent peer verify out-of-order receive data, offset movement, marker
clearance, and the transmitted URG flag and pointer. Host tests and
`make tcp-qemu-test` passed under BIOS and UEFI. The receive API is poll-based;
asynchronous urgent notifications remain unimplemented. Full TCP conformance
and physical NIC behavior remain open.

## 2026-12-28 — TCP urgent marker events

Receive marker arrival or forward movement now queues an unsolicited
four-byte IPC event for the connection owner. The TCP integration client
records the event while waiting for normal replies and verifies the marker's
offset in the independent out-of-order data exchange. The HTTP and DNS TCP
clients also consume these events without mistaking them for command replies.
The bounded polling query remains available. `make ipv6-tcp-test
tcp-stream-test` passed, as did the urgent event receive/clear assertions in
the independent TCP peer test under BIOS and UEFI QEMU with the EPYC-v4 model.
HTTP GET and DNS discovery, search, failover, UDP/TCP fallback and AAAA
resolution passed under both firmware modes. The DNS peer now accepts the
client's ECN-capable SYN and replies with ECE when ECN was offered. Its prior
exact-SYN check incorrectly rejected the valid `SYN+ECE+CWR` flags. No physical
AMD hardware was tested.

## 2026-12-28 — SACK-based early loss detection

TCP now applies both RFC 6675 `IsLost` tests to the first outstanding hole:
more than `(DupThresh - 1) * SMSS` SACKed bytes above it, or at least three
discontiguous SACK ranges. It can begin fast recovery on SACK evidence before
three duplicate ACKs arrive. Host coverage proves that two ranges do not
trigger this path and three do. `make tcp-stream-test tcp-qemu-test` passed,
including loss recovery in BIOS and UEFI QEMU with the EPYC-v4 profile.
`make http-qemu-test dns-qemu-test` also passed under both firmware modes.
RFC 6675 `SetPipe` estimates outstanding bytes from the scoreboard and
`HighRxt`. `NextSeg` now prioritizes lost holes, then available new data,
fallback holes and one bounded rescue retransmission. Host tests cover
multi-hole choice, fallback, rescue and pipe accounting. The independent QEMU
peer exercises loss recovery under BIOS and UEFI. If RTO interrupts SACK
recovery, the sender preserves its RecoveryPoint and suppresses another
recovery phase until cumulative ACK reaches that boundary; a host test checks
new SACKs below it and its release. Limited Transmit sends at most one MSS
for each of the first two duplicate ACKs, within the peer window and
`cwnd + 2 MSS`; it requires new SACK information when SACK is active and does
not change `cwnd`. Fast-recovery `ssthresh` excludes its sent bytes. Host tests
cover SACK and non-SACK sends, queued ACKs and partial acknowledgements. The
independent BIOS/UEFI QEMU peer verifies both Limited Transmit sends followed
by retransmission on the third duplicate ACK, an RTO retransmission of that
same missing range, suppression after new SACK information below the retained
RecoveryPoint, and release at the cumulative ACK boundary. Other recovery-after-
RTO details and broader conformance remain open. DSACK receive reporting has host
coverage, and the independent QEMU peer asserts both out-of-order and
cumulatively acknowledged cases.

## 2026-12-28 — Host and firmware regression pass

The complete `make test` suite passed, including host checks for the boot
tools, AFS and AEX images, CPU and ACPI parsing, memory, network protocols,
cryptography, desktop, terminal and arcade. `make qemu-test uefi-test` also
passed with QEMU's EPYC-v4 CPU model: BIOS smoke and corruption checks, E820
truncation, a larger BIOS kernel, UEFI smoke and GOP pixel checks, plus
rejection of empty, truncated and altered UEFI kernel files. This remains
emulator evidence; physical AMD validation was not performed.

## 2026-12-28 — 32-sector VirtIO block transfers

The VirtIO block driver now accepts up to 32 contiguous 512-byte sectors in a
single request. Its driver-owned DMA, read-ahead cache and asynchronous read
buffers share that bound. The self-test rejects zero and 33-sector requests,
reads a zeroed 32-sector region, writes a deterministic 16 KiB pattern, flushes
when supported and reads it back. The host then compares the persisted bytes.
Legacy and Modern QEMU block interfaces passed this check. The full recovery
matrix passed for Legacy, Transitional and Modern devices under BIOS and UEFI;
`make test` also passed. AFS still uses one 4 KiB block per request, and physical
storage remains untested.

AFS file reads now combine up to four adjacent 4 KiB blocks in a single
request, both in synchronous kernel reads and task-local asynchronous ring-3
reads. Short one-block reads retain the driver's existing read-ahead path.
`make afs-test` verifies that a 32 KiB read takes two 32-sector requests and
that an unaligned range uses the exact 24-sector request. BIOS QEMU's 9,000-byte
AFS file self-test passed through the batched path. The storage-write suite
passed all 28 normal, delayed and error configurations across BIOS/UEFI,
Legacy/Modern, and one/four CPUs; the 8,193-byte ring-3 read-back and persistence
checks passed. `make virtio-prefetch-qemu-test` passed its BIOS/UEFI mode and
fallback checks. On 2026-12-28, the combined `afs-mount-test` also passed after
fixing an AEX fixture's invalid-right mask and scheduler-sensitive child-state
assertions. The suite verified AFS reads, scoped child operations, multi-child
wait/reap, persistence after remount, journal recovery and corrupt-image
rejection. No physical disk was used.

## 2026-12-28 — DHCPv4 and IPv4 UDP QEMU acceptance

The controlled peer test completes DHCPv4 Discover/Offer/Request/Ack and T1
renewal, then checks address-conflict probing and announcement, on-link ARP
resolution, and a bidirectional IPv4 UDP PING/PONG exchange. The guest waits
for address activation before sending; the socket helper retries while ARP
resolution is pending. `make dhcp4-qemu-test` and `make ipv4-udp-qemu-test`
passed under BIOS and UEFI, including QEMU's EPYC-v4 CPU profile. The QEMU
socket harness now buffers partial frames after readiness notification. Actual
conflict-decline/reacquisition remains open. No physical AMD hardware or NIC
was used.

The DHCPv4 QEMU peer then left a T1 Renew unanswered. BIOS and UEFI tests
verified that the client switched to a broadcast Rebind without a Server
Identifier and accepted an ACK from a different server. The DHCP peer also
claims the offered address during ACD probing; the guest sends DHCPDECLINE,
waits through the cooldown, starts a fresh Discover, and accepts a different
address. The IPv4 UDP fixture ends after its round trip, so it retains DORA/T1
and UDP coverage without the long T2 wait.

## 2026-12-29 — Boot validation, NVMe DMA, desktop, and network checks

The boot-failure harness now mutates each of the nine kernel-image header
fields plus its checksum under BIOS and UEFI. It also checks a header ending
one byte early, an empty kernel file, a missing kernel file, BIOS disk failure,
and the required-CPU-feature failure. `make boot-failure-test` passed with the
expected stable code for every case. The test reuses one disposable disk image
per firmware so its matrix stays within the available filesystem space.

The NVMe integration run exposed that AFS can request a four-block, 16 KiB
read while the driver only held a single DMA page. The driver now reserves a
bounded contiguous data area, forms PRP2 for two-page transfers, and supplies a
PRP list for larger transfers. `make nvme-qemu-test` passed the full BIOS/UEFI
matrix: 512-byte and 4 KiB namespace LBAs, 64 KiB AFS write/readback/remount,
namespace ID 7, unsupported-LBA rejection, controller identity and recovery
faults, journal recovery, delayed concurrent reads, and MSI-X/polling paths.

Cross-area integration also passed: `make test`; `make
uefi-compositor-service-test`; `make virtio-net-test` (BIOS and UEFI TX/RX,
IPv6 control replies and rejection); and `make afs-mount-test` (guest-created
files, host validation, remount persistence, journal recovery and corrupt
image rejection). QEMU used the local Fedora 45 extracted binary with the
EPYC-v4 CPU model under TCG; these results do not establish bare-metal AMD,
physical display, network-card, or NVMe behavior.

## 2026-12-29 — Terminal variables, scripts, and desktop integration

The terminal now holds 16 session-local variables, validates names and value
limits, expands `$NAME` and `${NAME}` in ordinary command arguments, and reads
bounded nested scripts from AFS. Scripts share the terminal's working
directory and variables. The QEMU development-volume fixture sets a variable,
expands it into a directory-creation command, changes into that directory, and
continues with another command. `make terminal-test terminal-env-test
terminal-pipeline-test` passed, as did the full `make test` suite and
`make desktop-image-qemu-test`. The desktop test boots through OVMF/QEMU with
the EPYC-v4 CPU model and exercises the desktop, launchers, Files, Settings,
Editor, browser, games, terminal, AFS changes and close/taskbar controls.
Pipeline variable expansion, script conditionals and loops remain open.
These are host and emulator checks, not bare-metal AMD results.

## 2026-12-29 — Window terminal caret blink

The desktop terminal now uses the kernel tick counter to blink its input caret.
Key input immediately restores the visible phase. Its idle wait uses a bounded
event timeout so the caret can update while the terminal remains responsive to
compositor input. `make terminal-test` covers timing boundaries and tick wrap;
the full desktop QEMU interaction test passed for terminal, child process and
window-close behavior. The GOP boot console still has a static caret.

## 2026-12-29 — UEFI memory-service fault coverage

The boot-failure test now builds disposable UEFI loaders with compile-time
service wrappers. Under OVMF/QEMU, `make boot-failure-test` passed after
injecting kernel-page allocation failure (`0x05`), file-info pool allocation
failure (`0x05`), boot-info page allocation failure (`0x05`), first map-query
failure (`0x06`), persistent `ExitBootServices` failure (`0x07`), and a single
stale map key. The stale-key case refreshed the map and reached `AETHER OS
BOOT OK`; persistent failure halted with the expected error before kernel
entry. The pre-existing BIOS/UEFI header, checksum, disk, CPU, short, empty and
missing-file cases passed in the same run. The test uses QEMU TCG and OVMF;
real firmware behavior remains unverified.
`make uefi-test` also passed with the uninstrumented loader, verifying GOP
startup and empty, truncated and damaged-kernel rejection. After supplying the
task-local signing utilities and Python modules, `make
firmware-secureboot-qemu-test` passed: OVMF booted the provisioned signed
loader and rejected an unsigned replacement with `Access Denied`.

## 2026-12-29 — Parent-bounded task-child snapshots

Syscall 63 now returns a bounded snapshot of the caller's direct children,
including handles, READY/RUNNING/BLOCKED/EXITED state, and exit value for
zombies. It rejects capacity above four, reports required capacity without
partial writes, validates the output buffer and omits children after `TASK_WAIT`
reaps them. The AEX process probe covered the empty list, undersized buffer,
invalid pointer, live child, exited child and post-reap list under both BIOS and
UEFI QEMU. Verification: `make services-qemu-test` and
`make services-uefi-qemu-test`.

## 2026-12-29 — xHCI configuration and boot-HID discovery

The USB driver now posts a second Endpoint 0 control transfer to read the
Configuration Descriptor after the initial Device Descriptor. The bounded
descriptor walker finds alternate-setting-zero HID boot keyboard or mouse
interfaces, requires a HID descriptor advertising a nonzero Report descriptor,
and validates interrupt-IN endpoint address, transfer type, packet size, and
interval. It adds the interrupt-IN context with `Configure Endpoint`, then
completes `SET_CONFIGURATION` and HID `SET_PROTOCOL(boot)`. `make xhci-test`
passed descriptor bounds and malformed-record cases. `make xhci-qemu-test`
passed on BIOS and UEFI and configured the QEMU boot keyboard at endpoint
`0x81`, max packet 8, interval 7. The kernel now posts one interrupt-IN TRB,
checks xHCI events from the LAPIC timer, and re-arms the transfer after a
successful or short-packet completion. Boot-keyboard report translation is
covered by `make keyboard-hid-test`, including modifiers, duplicate held keys
and rollover reports. The first QMP delivery attempt did not produce a
Transfer Event; that diagnosis was superseded by the endpoint-context
correction documented below. Physical AMD USB compatibility remains
unverified. On 2026-12-29, the local rerun passed the BIOS setup
path and both host test targets (`make xhci-test keyboard-hid-test`). UEFI
setup was not re-run because this environment has no OVMF CODE or VARS firmware
files installed. This does not change the earlier BIOS/UEFI results above.

## 2026-12-29 — xHCI USB keyboard and mouse report delivery

The HID endpoint context now places interval in DW0 and endpoint type, CErr,
and maximum packet size in DW1. The previous layout let endpoint setup appear
successful without a working interrupt-IN configuration. The driver leaves
one interrupt-IN TD outstanding and re-arms it after completion. `make test`
passed all host checks. `make xhci-hid-qemu-test` passed in BIOS QEMU with
`pc,i8042=off`: QMP pressed and released `a`, xHCI completed both boot reports,
and the kernel observed input through the existing keyboard queue.

The mouse path normalizes the three-byte boot report and publishes signed X/Y
and button state through the queue consumed by the desktop compositor. The
host test covers movement, button transitions, owner isolation, duplicate
stationary reports, and queue capacity. `make xhci-mouse-qemu-test` passed in
BIOS QEMU after the compositor reported ready; QMP injected relative movement
and a left-button press, and the kernel observed `dx=12`, `dy=7`, `buttons=1`.
These are emulated input results only.
The existing `make xhci-qemu-test` passed its BIOS setup case but stopped
before UEFI because `/usr/share/edk2/ovmf/OVMF_VARS.fd` is absent in this
runtime. `make system-image-verify-test` passed. Physical AMD USB and UEFI HID
delivery remain unverified.

## 2026-12-29 — Multiple xHCI slots and shared event routing

Controller state is now indexed by xHCI slot instead of a single global USB
device. Boot enumerates every connected root port, configures each supported
HID endpoint independently, and routes Transfer Events by slot and TRB pointer.
The HID poller scans the bounded deferred-event queue so a command or stale
event cannot starve another slot's report. `make xhci-multi-qemu-test` passed
with keyboard and mouse connected simultaneously, separate HID slots, i8042
disabled, and the desktop compositor ready; QMP input reached both HID input
queues. Hotplug, disconnect, re-enumeration, UEFI report delivery, and physical
USB remain unverified.

## 2026-12-29 — Pipeline variable expansion

Terminal session variables are now expanded in parsed pipeline stage arguments
and input/output redirection paths. Expansion happens after parsing, so values
containing `|`, `<`, or `>` remain within one argument and cannot add operators.
The host tests cover plain and braced references, unset names, embedded
operators, and aggregate output bounds. The desktop image was rebuilt into the
GPT system disk and `scripts/test-desktop-image-qemu.py --system-disk --bios`
passed through the interactive terminal sequence, including `>> $destination`
and `cat $destination | run stream $operation`. The test exercises the actual
BIOS system-disk path in QEMU; UEFI was not tested in this environment because
OVMF firmware files are absent.

## 2026-12-29 — AFS script conditional blocks

The AFS script runner now handles nested `if`, `else`, and `fi` blocks, with a
maximum depth of four. Conditions support `defined NAME`, `$VALUE == TEXT`, and
`$VALUE != TEXT`, using the terminal's current variable table. Commands in
inactive branches are skipped, and malformed block structure or a missing `fi`
fails the script. Host tests cover condition results, nested state, skipped
commands, duplicate `else`, unmatched `fi`, and malformed conditions. The
rebuilt GPT system disk passed the full interactive desktop test under BIOS
QEMU; its AFS demo script created the branch-selected directory and completed.
UEFI and physical firmware remain unverified for this change.

## 2026-12-29 — xHCI QEMU regression refresh

The local QEMU 11.1.3 xHCI regression was rerun with the project-local QEMU
wrapper and OVMF firmware files. The combined run passed controller
enumeration under BIOS and UEFI, high-speed keyboard and mouse report delivery,
full-speed keyboard and mouse report delivery under both firmware paths, and
multi-device keyboard/mouse delivery plus mouse removal, slot disable and DMA
reclamation, keyboard continuity, replacement mouse enumeration and report
delivery under BIOS and UEFI. The full-speed hotplug path also passed under
both firmware paths. The run rebuilt the BIOS image, UEFI image, desktop AFS
image, and GPT system disk before exercising the tests. These results are
QEMU evidence only. Low-speed and SuperSpeed runtime HID coverage and physical
AMD controller behavior remain open; the local QEMU HID models do not expose
those cases.

## 2026-12-29 — Full regression and AMD host-CPU refresh

The current checkout passed `make test`, the BIOS boot/corruption/E820/large-
kernel checks in `make qemu-test`, and the OVMF smoke, GOP pixel and empty,
truncated and damaged kernel checks in `make uefi-test`. The UEFI run used the
project-local QEMU and OVMF files because this runtime does not install them in
the default system paths. `make host-kvm-test` also passed BIOS and UEFI with
the actual AMD Ryzen Z2 A host profile (family 23, model 144, stepping 2),
four vCPUs and the advertised AMD 2x2 topology. The UEFI desktop integration
test passed from the development volume, checking icon hover, application
launches, taskbar behavior, and window controls. Browser GET forms, including
repeated multiple-selection parameters, passed the independent HTTP and HTTPS
peer tests. These are QEMU/KVM results; bare-metal boot, physical storage and
peripheral behavior remain unverified.

## 2026-12-29 — Compositor test permissions and capture retention

The UEFI compositor test's unprivileged `start settings` case now expects the
storage-capacity denial marker: Settings checks the dedicated AFS-space right
before reading its configuration file. `make uefi-compositor-service-test`
passed both without capture output and with `AETHER_USER_COMPOSITOR_CAPTURE`
set, exporting the main and restarted desktop frames on request. Successful
runs now remove their temporary AEX build directory, disk image, variable copy,
serial log, and PPM frames; failed runs keep diagnostic artifacts. The cleanup
removed 58 accumulated generated PPMs and stale UUID-named compositor outputs,
recovering about 183 MiB on the Datos filesystem. Published PNG evidence under
`docs/assets/` was retained. This changes test-artifact retention only; desktop
runtime behavior is unchanged.

## 2026-12-29 — GPT system-disk boot and desktop interaction

Using the existing `build/AETHER-system.raw` as a read-only source with QEMU
snapshots, the GPT system-disk regression passed under UEFI and BIOS. UEFI
booted the desktop from its own AFS partition through VirtIO and NVMe, retained
the provisioned IID secret across reboot, isolated writes from unrelated disks,
and rejected duplicate ESP identities plus missing or damaged kernels. BIOS
passed VirtIO and NVMe boot, data writes and remounts, unrelated-disk isolation,
duplicate identity rejection, and rejection of damaged primary or backup GPT
and embedded kernel data. The full desktop interaction test then passed from
the GPT disk under both firmware paths, covering icon hover, app launches,
taskbar behavior and window controls. The source system image was not
regenerated during these runs. All evidence is emulated; bare-metal storage
and firmware behavior remain unverified.

## 2026-12-29 — ACPI power controls

ACPI discovery records a supported FADT Reset GAS and the static `\_S5`
package plus PM1 control ports. The reboot and poweroff syscalls require the
system-control right. Only the boot `init` starts with it, and it can delegate
or revoke it through task rights. The desktop terminal receives the right and
provides `reboot` and `poweroff` commands.

The implementation supports the 8-bit System I/O reset register, legacy 8042
reset fallback, the 16-bit PM1 System I/O control registers, and the
HW-reduced 8-bit Sleep Control register in System I/O space. Host ACPI fixtures
cover the HW-reduced one-value S5 package and reject unsupported GAS spaces.
The QEMU machines used here exercise PM1 shutdown, not HW-reduced shutdown.
AML methods such as `_PTS` and HW-reduced System Memory/PCI registers remain
unsupported.

`make acpi-test` passed RSDT/XSDT, MADT, supported and unsupported reset GAS,
static S5 encodings (with and without RootChar), and malformed FADT/DSDT cases.
The ACPI QEMU test passed under SeaBIOS and OVMF with four virtual CPUs. Both
firmwares exposed S5 types `0/0` and PM1a port `0x0604`; OVMF exposed reset port
`0x0cf9` with value `0x0f`, while SeaBIOS selected the 8042 fallback.
`make power-qemu-test` passed under BIOS and UEFI: a child lacking the control
right received `EACCES` for reboot and poweroff, and separate authorized init
runs caused QEMU reset and shutdown. Tests use a temporary 1 MiB AFS image and
do not modify the persistent desktop image. Physical firmware behavior and AML
method execution remain unverified.

The UEFI desktop integration test also launches the graphical terminal,
submits `poweroff`, and confirms QMP reports the guest in `shutdown` state.
This verifies the init-to-terminal capability delegation and the application
syscall path through ACPI S5, in addition to the init-shell poweroff test.

## 2026-12-29 — Explicit DNS over IPv4 UDP

Added an explicit user-space AAAA resolver over the bounded IPv4 UDP endpoint
service. It validates replies with the shared DNS parser, accepts packets only
from the configured IPv4 server and port, ignores mismatched or malformed
packets until timeout, and closes its binding on completion. The IPv4 UDP QEMU
client now validates an AAAA response from an independent test peer.

The explicit resolver passed against the deterministic peer under BIOS and
UEFI. This does not demonstrate public DNS interoperability; IPv4 DNS TCP
fallback and DNSSEC remain open.

## 2026-12-29 — DHCPv4 DNS server fallback

The IPv4 UDP QEMU client now uses the system DNS API instead of supplying a
server, port and transaction ID. The service exposes DHCPv4 option 6 entries
through router IPC, and the resolver tries them after RDNSS. The deterministic
peer verifies this path under BIOS and UEFI with the EPYC-v4 profile. A previous
run without that CPU profile failed because system DNS correctly reported that
no random source was available. The integration does not demonstrate public
DNS interoperability; IPv4 DNS TCP fallback and DNSSEC remain open.

## 2026-12-29 — Capability-gated process snapshots

Added syscall 67 for a bounded snapshot of live and exited AEX tasks, including
opaque handles, parent handles, states, exit values and executable names. The
new `SYSTEM_TASKS` right starts only on `init.aex`; task creation must explicitly
delegate it, and subtree revocation removes it. The desktop terminal receives
the capability and exposes the snapshot through `ps`; its normal jobs do not
inherit the right. The desktop fixture includes a child that verifies an
unauthorized snapshot request returns `EACCES`.

The kernel and userspace build passed, the full `make test` host suite passed,
and the desktop AFS image with the positive and negative fixtures built. The
desktop-image QEMU test could not run in this environment because
`qemu-system-x86_64` is not installed; BIOS/UEFI runtime evidence for syscall
67 remains pending. Physical AMD validation remains separate and untested.
