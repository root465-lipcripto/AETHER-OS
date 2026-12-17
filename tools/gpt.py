#!/usr/bin/env python3
"""Create a new GPT image containing an AFS image and an optional data partition."""
import argparse
import os
from pathlib import Path
import struct
import uuid
import zlib

import afs

AFS_TYPE = uuid.UUID("2126eaea-99d3-4046-88db-6d907e4c5c6d")
DATA_TYPE = uuid.UUID("0fc63daf-8483-4772-8e79-3d69d8477de4")
ESP_TYPE = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b")
BIOS_TYPE = uuid.UUID("21686148-6449-6e6f-744e-656564454649")
ENTRIES = 128
ENTRY_SIZE = 128
ZERO_CHUNK = bytes(1024 * 1024)


def crc(data):
    return zlib.crc32(data) & 0xffffffff


def copy_sparse(source, target):
    """Copy into a newly truncated image, leaving zero chunks as holes."""
    while chunk := source.read(len(ZERO_CHUNK)):
        if chunk == ZERO_CHUNK[:len(chunk)]:
            target.seek(len(chunk), os.SEEK_CUR)
        else:
            target.write(chunk)


def header(logical, current, alternate, first, last, disk_id, entries_lba, table_crc):
    data = bytearray(logical)
    struct.pack_into("<8sIIIIQQQQ16sQIII", data, 0, b"EFI PART", 0x10000, 92, 0, 0,
                     current, alternate, first, last, disk_id.bytes_le, entries_lba,
                     ENTRIES, ENTRY_SIZE, table_crc)
    struct.pack_into("<I", data, 16, crc(data[:92]))
    return data


def create_image(source: Path, output: Path, logical=512, other=None):
    if logical not in (512, 4096):
        raise ValueError("logical size must be 512 or 4096")
    if not source.is_file():
        raise ValueError("AFS source must be a regular file")
    afs.inspect_image(source)
    size = source.stat().st_size
    if size % 4096:
        raise ValueError("AFS size must be a multiple of 4096")
    if other is not None and (not other.is_file() or not other.stat().st_size):
        raise ValueError("other partition must be a nonempty regular file")
    contents = [(AFS_TYPE, "AETHER AFS", source)]
    if other is not None:
        contents.append((DATA_TYPE, "Data", other))
    create_partitioned_image(output, logical, contents)


def create_partitioned_image(output: Path, logical: int, contents, mbr_boot=None):
    """Write a new GPT image from regular files, aligned to 1 MiB."""
    if logical not in (512, 4096) or not 1 <= len(contents) <= ENTRIES:
        raise ValueError("unsupported logical size or partition count")
    table_blocks = ENTRIES * ENTRY_SIZE // logical
    first = 2 + table_blocks
    alignment = 1024 * 1024 // logical
    start = alignment
    partitions = []
    for kind, name, path in contents:
        if not path.is_file() or not path.stat().st_size:
            raise ValueError("partition source must be a nonempty regular file")
        end = start + (path.stat().st_size + logical - 1) // logical - 1
        partitions.append((kind, start, end, name, path))
        start = ((end + 1 + alignment - 1) // alignment) * alignment
    backup_table = end + 1
    last_lba = backup_table + table_blocks
    table = bytearray(ENTRIES * ENTRY_SIZE)
    for index, (kind, begin, finish, name, _) in enumerate(partitions):
        struct.pack_into("<16s16sQQQ72s", table, index * ENTRY_SIZE, kind.bytes_le,
                         uuid.uuid4().bytes_le, begin, finish, 0, name.encode("utf-16-le"))
    disk_id = uuid.uuid4()
    pmbr = bytearray(logical)
    struct.pack_into("<B3sB3sII", pmbr, 446, 0, b"\x00\x02\x00", 0xee,
                     b"\xff\xff\xff", 1, min(last_lba, 0xffffffff))
    pmbr[510:512] = b"\x55\xaa"
    if mbr_boot is not None:
        if logical != 512 or len(mbr_boot) != 512 or mbr_boot[510:] != b"\x55\xaa" or contents[0][0] != BIOS_TYPE:
            raise ValueError("BIOS bootstrap requires a 512-byte disk and first BIOS boot partition")
        code = bytearray(mbr_boot[:440])
        marker = b"AELBA32!"
        if code.count(marker) != 1:
            raise ValueError("invalid BIOS MBR patch marker")
        offset = code.index(marker) + len(marker)
        if offset + 4 > len(code):
            raise ValueError("invalid BIOS MBR patch offset")
        struct.pack_into("<I", code, offset, partitions[0][1])
        pmbr[:440] = code
    with output.open("xb") as image:
        image.truncate((last_lba + 1) * logical)
        def put(lba, data):
            image.seek(lba * logical)
            image.write(data)
        put(0, pmbr)
        put(1, header(logical, 1, last_lba, first, end, disk_id, 2, crc(table)))
        put(2, table)
        put(backup_table, table)
        put(last_lba, header(logical, last_lba, 1, first, end, disk_id, backup_table, crc(table)))
        for _, begin, _, _, path in partitions:
            image.seek(begin * logical)
            with path.open("rb") as part:
                copy_sparse(part, image)
        image.flush()
        os.fsync(image.fileno())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="existing AFS image")
    parser.add_argument("output", type=Path, help="new image file, must not exist")
    parser.add_argument("--logical-size", type=int, choices=(512, 4096), default=512)
    parser.add_argument("--other", type=Path, help="optional file for a separate data partition")
    args = parser.parse_args()
    create_image(args.source, args.output, args.logical_size, args.other)
    print(f"Created {args.output}")


if __name__ == "__main__":
    main()
