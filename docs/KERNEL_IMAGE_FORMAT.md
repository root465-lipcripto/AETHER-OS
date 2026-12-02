# AETHER kernel image format, version 1

The BIOS and UEFI boot paths consume the same flat x86-64 kernel image. Its
header is placed at a linker-defined offset after the small entry stub. The
entry address for version 1 is the first byte of the image; the header is not
an executable entry point.

All integers are little-endian. The header is 56 bytes:

| Offset | Width | Field | Version 1 requirement |
| ---: | ---: | --- | --- |
| 0 | 8 | Magic | `0x4e52454b48544541` (stored as the ASCII bytes `AETHKERN`) |
| 8 | 4 | Version | `1` |
| 12 | 4 | Header size | `56` |
| 16 | 4 | Architecture | `1` means x86-64 |
| 20 | 4 | Flags | `0` |
| 24 | 8 | File size | Exact flat-image byte count |
| 32 | 8 | Memory size | Linked image span including `.bss` |
| 40 | 8 | Entry offset | `0` |
| 48 | 4 | Image hash | FNV-1a 32-bit value |
| 52 | 4 | Reserved | `0` |

The hash uses the FNV-1a 32-bit offset basis `0x811c9dc5` and prime
`0x01000193`, wrapping arithmetic modulo 2^32. Bytes 48–51 are treated as zero
while calculating the hash. This detects accidental truncation or corruption;
it is not a cryptographic signature and does not authenticate the image.

The host build seals the header after linking. BIOS stage 2 checks the fixed
format fields, exact file and memory bounds, entry offset, and hash before
copying and executing the payload. The UEFI loader checks the same fields and
hash before allocating the kernel or exiting boot services. Both reject data
that does not match the linked image layout. Changing this format requires
updating both loaders and the host finalizer together.
