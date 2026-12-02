#!/usr/bin/env python3
"""Create and inspect the first host-side AETHER File System image format."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import struct
import sys
import zlib

BLOCK_SIZE = 4096
SECTOR_SIZE = 512
MIN_IMAGE_SIZE = 1024 * 1024
MAX_IMAGE_SIZE = 1 << 40
SUPER_MAGIC = b"AETHERFS"
INODE_MAGIC = b"AINO"
DIR_MAGIC = b"ADIR"
VERSION = 1
SUPER_CRC_OFFSET = 104
INODE_SIZE = 128
INODE_CRC_OFFSET = INODE_SIZE - 4
DIR_HEADER_SIZE = 64
DIR_ENTRY_SIZE = 64
DIR_ENTRY_COUNT = (BLOCK_SIZE - DIR_HEADER_SIZE) // DIR_ENTRY_SIZE
DIR_CRC_OFFSET = DIR_HEADER_SIZE - 4


class AFSError(ValueError):
    """An invalid or unsupported AFS image."""


def crc_block(data: bytes | bytearray, checksum_offset: int) -> int:
    copy = bytearray(data)
    struct.pack_into("<I", copy, checksum_offset, 0)
    return zlib.crc32(copy) & 0xFFFFFFFF


def seal(data: bytearray, checksum_offset: int) -> bytes:
    struct.pack_into("<I", data, checksum_offset, 0)
    struct.pack_into("<I", data, checksum_offset, crc_block(data, checksum_offset))
    return bytes(data)


def check_crc(data: bytes, checksum_offset: int, what: str) -> None:
    if len(data) != BLOCK_SIZE:
        raise AFSError(f"{what}: incomplete block")
    stored = struct.unpack_from("<I", data, checksum_offset)[0]
    actual = crc_block(data, checksum_offset)
    if stored != actual:
        raise AFSError(f"{what}: checksum mismatch")


def inode_count_for(total_blocks: int) -> int:
    return min(4096, max(64, total_blocks // 8))


def make_superblock(total_blocks: int, bitmap_blocks: int, inode_blocks: int,
                    inode_count: int, data_start: int, bitmap_crc: int) -> bytes:
    block = bytearray(BLOCK_SIZE)
    block[:8] = SUPER_MAGIC
    struct.pack_into("<HHI", block, 8, VERSION, 128, BLOCK_SIZE)
    struct.pack_into("<QQQQQQQQ", block, 16,
                     total_blocks, 1, bitmap_blocks, 1 + bitmap_blocks,
                     inode_blocks, data_start, total_blocks - 1, inode_count)
    struct.pack_into("<IIQ", block, 80, 1, INODE_SIZE, data_start)
    struct.pack_into("<Q", block, 96, 0)  # Feature flags, all unsupported bits clear.
    struct.pack_into("<I", block, 108, bitmap_crc)
    return seal(block, SUPER_CRC_OFFSET)


def make_inode(root_dir_block: int) -> bytes:
    inode = bytearray(INODE_SIZE)
    inode[:4] = INODE_MAGIC
    struct.pack_into("<HHIIIIIIQQQQ", inode, 4,
                     VERSION, 2, 0, 0o755, 0, 0, 2, 1,
                     BLOCK_SIZE, 1, root_dir_block, 1)
    return seal(inode, INODE_CRC_OFFSET)


def make_directory(root_inode: int = 1) -> bytes:
    block = bytearray(BLOCK_SIZE)
    block[:4] = DIR_MAGIC
    struct.pack_into("<HHI", block, 4, VERSION, DIR_ENTRY_SIZE, 2)
    for index, name in enumerate((b".", b"..")):
        offset = DIR_HEADER_SIZE + index * DIR_ENTRY_SIZE
        struct.pack_into("<IBB", block, offset, root_inode, 2, len(name))
        block[offset + 8:offset + 8 + len(name)] = name
    return seal(block, DIR_CRC_OFFSET)


def layout_for(image_size: int) -> dict[str, int]:
    if image_size < MIN_IMAGE_SIZE:
        raise AFSError(f"image must be at least {MIN_IMAGE_SIZE} bytes")
    if image_size > MAX_IMAGE_SIZE:
        raise AFSError(f"image exceeds the {MAX_IMAGE_SIZE}-byte v1 limit")
    if image_size % BLOCK_SIZE:
        raise AFSError(f"image size must be a multiple of {BLOCK_SIZE} bytes")
    total = image_size // BLOCK_SIZE
    bitmap_blocks = (total + BLOCK_SIZE * 8 - 1) // (BLOCK_SIZE * 8)
    inode_count = inode_count_for(total)
    inode_blocks = (inode_count * INODE_SIZE + BLOCK_SIZE - 1) // BLOCK_SIZE
    inode_start = 1 + bitmap_blocks
    data_start = inode_start + inode_blocks
    root_dir_block = data_start
    backup = total - 1
    if root_dir_block >= backup:
        raise AFSError("image is too small for AFS metadata")
    return {
        "total_blocks": total,
        "bitmap_start": 1,
        "bitmap_blocks": bitmap_blocks,
        "inode_start": inode_start,
        "inode_blocks": inode_blocks,
        "data_start": data_start,
        "root_dir_block": root_dir_block,
        "backup_superblock": backup,
        "inode_count": inode_count,
    }


def format_image(path: Path, image_size: int) -> dict[str, int]:
    layout = layout_for(image_size)
    # O_EXCL refuses existing files and symlinks. Formatting never overwrites a path.
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb") as image:
            image.truncate(image_size)
            bitmap = bytearray(layout["bitmap_blocks"] * BLOCK_SIZE)
            reserved = [0]
            reserved.extend(range(layout["bitmap_start"],
                                  layout["bitmap_start"] + layout["bitmap_blocks"]))
            reserved.extend(range(layout["inode_start"],
                                  layout["inode_start"] + layout["inode_blocks"]))
            reserved.extend((layout["root_dir_block"], layout["backup_superblock"]))
            for block_number in reserved:
                bitmap[block_number >> 3] |= 1 << (block_number & 7)
            bit_capacity = len(bitmap) * 8
            for block_number in range(layout["total_blocks"], bit_capacity):
                bitmap[block_number >> 3] |= 1 << (block_number & 7)
            superblock = make_superblock(
                layout["total_blocks"], layout["bitmap_blocks"],
                layout["inode_blocks"], layout["inode_count"], layout["data_start"],
                zlib.crc32(bitmap) & 0xFFFFFFFF)
            image.seek(0)
            image.write(superblock)
            image.seek(layout["bitmap_start"] * BLOCK_SIZE)
            image.write(bitmap)

            image.seek(layout["inode_start"] * BLOCK_SIZE)
            image.write(make_inode(layout["root_dir_block"]))
            image.seek(layout["root_dir_block"] * BLOCK_SIZE)
            image.write(make_directory())
            image.seek(layout["backup_superblock"] * BLOCK_SIZE)
            image.write(superblock)
            image.flush()
            os.fsync(image.fileno())
    except BaseException:
        # Keep a partial new image as evidence for inspection; never touch another path.
        raise
    return layout


def read_block(image, block_number: int) -> bytes:
    image.seek(block_number * BLOCK_SIZE)
    data = image.read(BLOCK_SIZE)
    if len(data) != BLOCK_SIZE:
        raise AFSError(f"block {block_number}: truncated image")
    return data


def parse_superblock(block: bytes, image_size: int, where: str) -> dict[str, int]:
    check_crc(block, SUPER_CRC_OFFSET, where)
    if block[:8] != SUPER_MAGIC:
        raise AFSError(f"{where}: bad magic")
    version, header_size, block_size = struct.unpack_from("<HHI", block, 8)
    if version != VERSION:
        raise AFSError(f"{where}: unsupported version {version}")
    if header_size != 128 or block_size != BLOCK_SIZE:
        raise AFSError(f"{where}: unsupported header or block size")
    values = struct.unpack_from("<QQQQQQQQ", block, 16)
    keys = ("total_blocks", "bitmap_start", "bitmap_blocks", "inode_start",
            "inode_blocks", "data_start", "backup_superblock", "inode_count")
    layout = dict(zip(keys, values))
    root_inode, inode_size, root_dir_block = struct.unpack_from("<IIQ", block, 80)
    features = struct.unpack_from("<Q", block, 96)[0]
    bitmap_crc = struct.unpack_from("<I", block, 108)[0]
    if features:
        raise AFSError(f"{where}: unsupported feature flags 0x{features:x}")
    if root_inode != 1 or inode_size != INODE_SIZE:
        raise AFSError(f"{where}: unsupported root inode or inode size")
    if layout["total_blocks"] * BLOCK_SIZE != image_size:
        raise AFSError(f"{where}: image length does not match declared block count")
    expected = layout_for(image_size)
    for key, expected_value in expected.items():
        if key == "root_dir_block":
            continue
        if layout.get(key) != expected_value:
            raise AFSError(f"{where}: invalid {key}")
    if root_dir_block != expected["root_dir_block"]:
        raise AFSError(f"{where}: invalid root directory location")
    return {**layout, "root_inode": root_inode, "inode_size": inode_size,
            "root_dir_block": root_dir_block, "bitmap_crc": bitmap_crc}


def inspect_image(path: Path) -> dict[str, int | str]:
    if not path.is_file():
        raise AFSError("image must be a regular file")
    image_size = path.stat().st_size
    if image_size % BLOCK_SIZE:
        raise AFSError("image size is not block aligned")
    if image_size < MIN_IMAGE_SIZE or image_size > MAX_IMAGE_SIZE:
        raise AFSError("image size is outside the AFS v1 limits")
    with path.open("rb") as image:
        primary = read_block(image, 0)
        layout = parse_superblock(primary, image_size, "primary superblock")
        backup = read_block(image, layout["backup_superblock"])
        parse_superblock(backup, image_size, "backup superblock")
        if backup != primary:
            raise AFSError("primary and backup superblocks differ")

        bitmap_bytes = layout["bitmap_blocks"] * BLOCK_SIZE
        image.seek(layout["bitmap_start"] * BLOCK_SIZE)
        bitmap = image.read(bitmap_bytes)
        if len(bitmap) != bitmap_bytes:
            raise AFSError("bitmap: truncated image")
        if (zlib.crc32(bitmap) & 0xFFFFFFFF) != layout["bitmap_crc"]:
            raise AFSError("bitmap: checksum mismatch")
        reserved = [0]
        reserved.extend(range(layout["bitmap_start"],
                              layout["bitmap_start"] + layout["bitmap_blocks"]))
        reserved.extend(range(layout["inode_start"],
                              layout["inode_start"] + layout["inode_blocks"]))
        reserved.extend((layout["root_dir_block"], layout["backup_superblock"]))
        for block_number in reserved:
            if not (bitmap[block_number >> 3] & (1 << (block_number & 7))):
                raise AFSError(f"bitmap: reserved block {block_number} is marked free")
        for block_number in range(layout["total_blocks"], bitmap_bytes * 8):
            if not (bitmap[block_number >> 3] & (1 << (block_number & 7))):
                raise AFSError("bitmap: out-of-range block is marked free")

        image.seek(layout["inode_start"] * BLOCK_SIZE)
        root_inode = image.read(INODE_SIZE)
        if len(root_inode) != INODE_SIZE:
            raise AFSError("root inode: truncated image")
        inode_checksum = struct.unpack_from("<I", root_inode, INODE_CRC_OFFSET)[0]
        inode_copy = bytearray(BLOCK_SIZE)
        inode_copy[:INODE_SIZE] = root_inode
        struct.pack_into("<I", inode_copy, INODE_CRC_OFFSET, 0)
        if inode_checksum != (zlib.crc32(inode_copy[:INODE_SIZE]) & 0xFFFFFFFF):
            raise AFSError("root inode: checksum mismatch")
        if root_inode[:4] != INODE_MAGIC:
            raise AFSError("root inode: bad magic")
        fields = struct.unpack_from("<HHIIIIIIQQQQ", root_inode, 4)
        (inode_version, kind, flags, mode, uid, gid, links, extent_count,
         size, generation, extent_start, extent_blocks) = fields
        if (inode_version, kind, flags, mode, uid, gid, links, extent_count,
                size, generation, extent_start, extent_blocks) != (
                VERSION, 2, 0, 0o755, 0, 0, 2, 1, BLOCK_SIZE, 1,
                layout["root_dir_block"], 1):
            raise AFSError("root inode: unsupported fields")

        directory = read_block(image, layout["root_dir_block"])
        check_crc(directory, DIR_CRC_OFFSET, "root directory")
        version, entry_size, entry_count = struct.unpack_from("<HHI", directory, 4)
        if (directory[:4] != DIR_MAGIC or version != VERSION or
                entry_size != DIR_ENTRY_SIZE or entry_count != 2):
            raise AFSError("root directory: unsupported header")
        entries = []
        for index in range(entry_count):
            offset = DIR_HEADER_SIZE + index * DIR_ENTRY_SIZE
            inode_id, entry_kind, name_length = struct.unpack_from("<IBB", directory, offset)
            if name_length == 0 or name_length > 56:
                raise AFSError("root directory: invalid entry name length")
            name = directory[offset + 8:offset + 8 + name_length]
            entries.append((inode_id, entry_kind, name))
        if entries != [(1, 2, b"."), (1, 2, b"..")]:
            raise AFSError("root directory: invalid initial entries")

        used_blocks = 0
        for index, byte in enumerate(bitmap):
            valid_bits = min(8, max(0, layout["total_blocks"] - index * 8))
            if valid_bits:
                used_blocks += (byte & ((1 << valid_bits) - 1)).bit_count()
        return {
            **layout,
            "format": "AFS",
            "version": VERSION,
            "block_size": BLOCK_SIZE,
            "image_size": image_size,
            "used_blocks": used_blocks,
            "free_blocks": layout["total_blocks"] - used_blocks,
        }


def parse_size(text: str) -> int:
    try:
        value = int(text, 10)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("size must be an integer number of MiB") from exc
    if value <= 0:
        raise argparse.ArgumentTypeError("size must be positive")
    return value * 1024 * 1024


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    format_parser = commands.add_parser("format", help="create a new AFS image (never overwrite)")
    format_parser.add_argument("image", type=Path)
    format_parser.add_argument("--size-mib", type=parse_size, required=True)
    for command in ("inspect", "check"):
        sub = commands.add_parser(command, help="validate and report an AFS image")
        sub.add_argument("image", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "format":
            layout = format_image(args.image, args.size_mib)
            report = {"format": "AFS", "version": VERSION,
                      "image_size": args.size_mib, **layout}
            print(json.dumps(report, sort_keys=True))
        else:
            report = inspect_image(args.image)
            if args.command == "inspect":
                print(json.dumps(report, sort_keys=True, indent=2))
            else:
                print(f"AFS v1 image check passed: {report['total_blocks']} blocks, "
                      f"{report['free_blocks']} free")
    except (AFSError, OSError) as exc:
        print(f"afs: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
