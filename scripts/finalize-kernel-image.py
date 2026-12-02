#!/usr/bin/env python3
"""Validate and seal the flat kernel image using its embedded AETHER header."""

import struct
import subprocess
import sys
from pathlib import Path

elf_path = Path(sys.argv[1])
image_path = Path(sys.argv[2])
symbols = {}
for line in subprocess.check_output(["nm", "-n", str(elf_path)], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3:
        symbols[fields[2]] = int(fields[0], 16)

required = ("_start", "aether_kernel_image_header", "__kernel_file_end",
            "__bss_end", "__kernel_data_end", "kernel_end")
if any(name not in symbols for name in required):
    raise SystemExit("kernel linker is missing a required image-layout symbol")
entry = symbols["_start"]
header_address = symbols["aether_kernel_image_header"]
file_size = symbols["__kernel_file_end"] - entry
memory_size = symbols["kernel_end"] - entry
header_offset = header_address - entry
if (symbols["kernel_end"] != symbols["__kernel_data_end"] or
        symbols["kernel_end"] < symbols["__bss_end"] or
        memory_size < file_size or memory_size < symbols["__bss_end"] - entry):
    raise SystemExit("kernel memory span must include the complete BSS")
image = bytearray(image_path.read_bytes())
if len(image) != file_size or not (0 <= header_offset <= len(image) - 56):
    raise SystemExit("flat kernel size does not match linker image bounds")

fields = struct.unpack_from("<QIIIIQQQII", image, header_offset)
magic, version, header_size, architecture, flags, _declared_file, _declared_memory, _entry_offset, _hash, reserved = fields
if (magic != 0x4E52454B48544541 or version != 1 or header_size != 56 or
        architecture != 1 or flags != 0 or reserved != 0):
    raise SystemExit("kernel image header constants are invalid")

struct.pack_into("<QQQ", image, header_offset + 24, file_size, memory_size, 0)
struct.pack_into("<I", image, header_offset + 48, 0)
hash_value = 0x811C9DC5
for byte in image:
    hash_value = ((hash_value ^ byte) * 0x01000193) & 0xFFFFFFFF
struct.pack_into("<I", image, header_offset + 48, hash_value)
image_path.write_bytes(image)

# Keep the ELF's loadable header byte-for-byte consistent with the sealed flat image.
elf = bytearray(elf_path.read_bytes())
if elf[:6] != b"\x7fELF\x02\x01":
    raise SystemExit("kernel ELF must be 64-bit little-endian")
program_offset = struct.unpack_from("<Q", elf, 32)[0]
program_entry_size, program_count = struct.unpack_from("<HH", elf, 54)
header_file_offset = None
for index in range(program_count):
    record = program_offset + index * program_entry_size
    kind, _flags, offset, virtual, _physical, file_bytes, _memory_bytes, _align = struct.unpack_from(
        "<IIQQQQQQ", elf, record
    )
    if kind == 1 and virtual <= header_address < virtual + file_bytes:
        header_file_offset = offset + (header_address - virtual) + 48
        break
if header_file_offset is None:
    raise SystemExit("kernel image header is not in a loadable ELF segment")
elf_header_file_offset = header_file_offset - 48
elf[elf_header_file_offset:elf_header_file_offset + 56] = image[header_offset:header_offset + 56]
struct.pack_into("<I", elf, header_file_offset, hash_value)
elf_path.write_bytes(elf)
print(header_offset, file_size, memory_size)
