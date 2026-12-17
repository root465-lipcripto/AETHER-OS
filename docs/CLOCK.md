# UTC clock

The kernel reads the PC-compatible CMOS real-time clock once during
bootstrap, before secondary CPUs and interrupts start. It waits for an
update-safe sample, checks the battery-valid flag and decodes binary or BCD
values in 12-hour or 24-hour format. The two-digit year is interpreted as
2000–2099. Leap seconds are unsupported.

`CLOCK_UTC` (syscall 44) returns a decimal `YYYYMMDDHHMMSS` value.
It returns zero if the boot sample was unavailable or the date exceeds
the supported calendar range. Elapsed time is derived from the kernel's
100 Hz timer tick counter. The existing `CLOCK_TICKS` remains monotonic.

The firmware clock must be configured to UTC. Its accuracy is not
authenticated, and timer interrupts can lag wall time under emulation or
heavy interrupt masking. AETHER does not yet synchronize or correct the
clock. Certificate validation depends on the operator maintaining a correct
clock. CMOS access is limited to boot and restores NMI delivery afterward.

## Verification

`make rtc-test` compares 1,000 dates against Python's UTC calendar in all
four CMOS encoding modes and checks invalid values. `make rtc-qemu-test`
boots BIOS and UEFI with one and four virtual CPUs, compares the guest's UTC
with the host's UTC within a two-minute window and checks that the syscall
advances across timer ticks. QEMU's RTC configuration is described in the
[QEMU invocation documentation](https://www.qemu.org/docs/master/system/invocation.html).
