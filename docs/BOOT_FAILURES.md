# Boot failure records

AetherBoot emits a stable record when it detects a fatal loader error. The
record has the form `AETHER BOOT ERROR code=0x03`, using two lowercase
hexadecimal digits. BIOS writes it to the text console and I/O port `0xe9`.
UEFI writes it to the firmware console and the same port while boot services
are available. After an ExitBootServices attempt, the loader uses only the
debug port for failures and halts if recovery fails. QEMU can capture that port
with `-debugcon` and
`-global isa-debugcon.iobase=0xe9`. Physical machines need a suitable debug
device to capture port output.

| Code | Meaning | Loader |
| --- | --- | --- |
| `0x01` | BIOS could not read stage 2 | BIOS |
| `0x02` | Required CPU features are missing | BIOS |
| `0x03` | Invalid, incomplete or out-of-bounds kernel header or image | BIOS, UEFI |
| `0x04` | Kernel image checksum mismatch | BIOS, UEFI |
| `0x05` | Firmware memory allocation failed | UEFI |
| `0x06` | Firmware memory map could not be obtained | UEFI |
| `0x07` | ExitBootServices failed after retries | UEFI |
| `0x08` | Firmware protocol or kernel file I/O failed | UEFI |

The checksum detects accidental corruption and does not authenticate the
image. These codes cover loader failures detected before kernel entry.
Kernel exceptions use their own diagnostic output.

Run `make boot-failure-test` to check BIOS disk and CPU failures, then corrupt
each kernel-header field and the checksum under both BIOS and UEFI. UEFI also
checks a header cut one byte short, an empty kernel file, and a missing kernel
file. The test reuses disposable images to bound disk use and verifies that the
kernel did not start. Allocation, memory-map and ExitBootServices failures
have no injected QEMU coverage yet.
