#!/usr/bin/env python3
"""Pack and validate the bounded AEX v1 flat executable format."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import stat
import struct
import sys
import zlib

MAGIC = b"AEX1"
VERSION = 1
HEADER = struct.Struct("<4sHHIIIIIIIHHI20s")
CHECKSUM_OFFSET = 40
MAX_CODE = 256 * 1024
MAX_DATA_BSS = 256 * 1024
MAX_IMAGE = 1024 * 1024
MAX_STACK_PAGES = 8
ALIGNMENT = 16


class AEXError(ValueError):
    pass


def validate(data: bytes) -> dict[str, int | str]:
    if len(data) < HEADER.size or len(data) > MAX_IMAGE:
        raise AEXError("AEX image size is outside supported bounds")
    (magic, version, header_size, image_size, entry, code_offset, code_size,
     data_offset, data_size, bss_size, stack_pages, flags, checksum,
     reserved) = HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION or header_size != HEADER.size:
        raise AEXError("unsupported AEX magic, version, or header size")
    if image_size != len(data) or flags != 0 or reserved != bytes(20):
        raise AEXError("invalid AEX image size, flags, or reserved bytes")
    if (code_offset != HEADER.size or not 0 < code_size <= MAX_CODE or
            entry >= code_size or data_size + bss_size > MAX_DATA_BSS or
            not 1 <= stack_pages <= MAX_STACK_PAGES):
        raise AEXError("AEX section or stack limits are invalid")
    wanted_data_offset = (code_offset + code_size + ALIGNMENT - 1) & ~(ALIGNMENT - 1)
    if data_offset != wanted_data_offset or data_offset + data_size != image_size:
        raise AEXError("AEX code/data sections overlap or leave trailing bytes")
    if any(data[code_offset + code_size:data_offset]):
        raise AEXError("AEX alignment padding must be zero")
    copy = bytearray(data)
    struct.pack_into("<I", copy, CHECKSUM_OFFSET, 0)
    if zlib.crc32(copy) & 0xFFFFFFFF != checksum:
        raise AEXError("AEX checksum mismatch")
    return {"format": "AEX", "version": version, "image_size": image_size,
            "entry_offset": entry, "code_size": code_size,
            "data_size": data_size, "bss_size": bss_size,
            "stack_pages": stack_pages}


def pack(output: Path, code_path: Path, data_path: Path, entry: int,
         bss_size: int, stack_pages: int) -> dict[str, int | str]:
    for path in (code_path, data_path):
        if not stat.S_ISREG(path.stat().st_mode):
            raise AEXError("code and data inputs must be regular files")
    return pack_image(output, code_path.read_bytes(), data_path.read_bytes(),
                      entry, bss_size, stack_pages)


def pack_image(output: Path, code: bytes, initialized: bytes, entry: int,
               bss_size: int, stack_pages: int) -> dict[str, int | str]:
    if len(code) == 0 or len(code) > MAX_CODE:
        raise AEXError("code size is outside supported bounds")
    if bss_size < 0 or len(initialized) + bss_size > MAX_DATA_BSS:
        raise AEXError("data and BSS exceed supported bounds")
    if entry < 0 or entry >= len(code):
        raise AEXError("entry offset is outside the code segment")
    if not 1 <= stack_pages <= MAX_STACK_PAGES:
        raise AEXError("stack pages must be between 1 and 8")
    data_offset = (HEADER.size + len(code) + ALIGNMENT - 1) & ~(ALIGNMENT - 1)
    image_size = data_offset + len(initialized)
    if image_size > MAX_IMAGE:
        raise AEXError("AEX image exceeds the 1 MiB limit")
    image = bytearray(image_size)
    image[HEADER.size:HEADER.size + len(code)] = code
    image[data_offset:] = initialized
    HEADER.pack_into(image, 0, MAGIC, VERSION, HEADER.size, image_size,
                     entry, HEADER.size, len(code), data_offset, len(initialized),
                     bss_size, stack_pages, 0, 0, bytes(20))
    struct.pack_into("<I", image, CHECKSUM_OFFSET,
                     zlib.crc32(image) & 0xFFFFFFFF)
    with output.open("xb") as stream:
        stream.write(image)
    return validate(bytes(image))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    packer = commands.add_parser("pack", help="pack code and data into a new AEX image")
    packer.add_argument("output", type=Path)
    packer.add_argument("--code", type=Path, required=True)
    packer.add_argument("--data", type=Path)
    packer.add_argument("--entry", type=int, default=0)
    packer.add_argument("--bss-size", type=int, default=0)
    packer.add_argument("--stack-pages", type=int, default=1)
    checker = commands.add_parser("check", help="validate an AEX image")
    checker.add_argument("image", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "pack":
            if args.data:
                report = pack(args.output, args.code, args.data, args.entry,
                              args.bss_size, args.stack_pages)
            else:
                report = pack_image(args.output, args.code.read_bytes(), b"",
                                    args.entry, args.bss_size, args.stack_pages)
        else:
            report = validate(args.image.read_bytes())
        print(json.dumps(report, sort_keys=True))
    except (AEXError, OSError, struct.error) as exc:
        print(f"AEX error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
