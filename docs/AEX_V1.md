# AEX version 1 executable format

AEX v1 is a small flat executable container for early AETHER ring-3 programs. It has no relocations, imports, dynamic linker, or implicit runtime. The entry point is raw x86-64 code and must use the currently implemented syscall ABI directly. CRC-32 detects accidental image damage; it does not authenticate a publisher.

All integers are little-endian. The fixed 64-byte header is followed by code, zero padding to a 16-byte boundary, and initialized data. The CRC-32 field is treated as zero while calculating the checksum over the complete image.

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 4 | Magic `AEX1` |
| 4 | 2 | Version (`1`) |
| 6 | 2 | Header size (`64`) |
| 8 | 4 | Total image size |
| 12 | 4 | Entry offset within code |
| 16 | 4 | Code file offset (`64`) |
| 20 | 4 | Code size |
| 24 | 4 | Data file offset, aligned to 16 bytes after code |
| 28 | 4 | Initialized data size |
| 32 | 4 | Zero-initialized BSS size |
| 36 | 2 | Stack size in pages (`1..8`) |
| 38 | 2 | Flags (must be zero) |
| 40 | 4 | CRC-32 of the whole image with this field zeroed |
| 44 | 20 | Reserved (must be zero) |

The loader accepts at most a 1 MiB file, 256 KiB of code, and 256 KiB combined initialized data and BSS. Code, data, and stack receive separate user mappings: code is read-only/executable, data and stack are read/write/NX, and the stack has one unmapped guard page on each side. The data and stack mappings occupy separate bounded virtual ranges, so maximum-sized data+BSS cannot overlap the stack guard. Physical pages are zeroed before loading; this also supplies BSS and final-page padding. The image is validated in full before a task is made runnable. Host and kernel validators accept the configured maximum and reject one byte above it.

Host tools can package and inspect a flat code file:

```sh
python3 tools/aex.py pack build/example.aex --code build/example.bin \
  --data build/example.data --entry 0 --bss-size 256 --stack-pages 2
python3 tools/aex.py check build/example.aex
```

The output path is created exclusively. AFS stores the resulting image as a regular file; the kernel reads it through the AFS file-read API. The current loader and task pool are single-CPU and bounded. AEX does not yet define arguments, environment variables, a C runtime, standard streams, dynamic libraries, or a stable application compatibility promise. Executable instructions are not sandboxed from other kernel bugs; ring-3 page permissions and syscall validation are the current isolation boundary.

The BIOS QEMU acceptance path loads an AEX root task and later launches a second copy through a filename-scoped EXECUTE capability. Each checks its initialized data and zeroed BSS from ring 3, exits through the syscall ABI, and has its address space and physical pages reclaimed. The test also mutates a code byte without updating the CRC and requires the kernel loader to reject that image.
