#!/usr/bin/env python3
"""Create and inspect the first host-side AETHER File System image format."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import struct
import stat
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
JOURNAL_BLOCKS = 40
FEATURE_REDO_JOURNAL = 1
JOURNAL_MAGIC = b"AFSJNL1\0"
JOURNAL_HEADER_CRC_OFFSET = 500
JOURNAL_TARGET_MAX = JOURNAL_BLOCKS - 2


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


def make_journal_header(sequence: int, state: int,
                        targets: list[tuple[int, bytes]]) -> bytes:
    if state not in (0, 1) or len(targets) > JOURNAL_TARGET_MAX:
        raise AFSError("invalid journal header state or target count")
    if (state == 0 and targets) or (state == 1 and not targets):
        raise AFSError("journal state does not match its target list")
    block = bytearray(BLOCK_SIZE)
    block[:8] = JOURNAL_MAGIC
    struct.pack_into("<IIQII", block, 8, 1, state, sequence, len(targets), 0)
    for index, (block_number, payload) in enumerate(targets):
        if len(payload) != BLOCK_SIZE:
            raise AFSError("journal targets must contain complete filesystem blocks")
        struct.pack_into("<Q", block, 32 + index * 8, block_number)
        struct.pack_into("<I", block, 344 + index * 4, zlib.crc32(payload) & 0xFFFFFFFF)
    return seal(block, JOURNAL_HEADER_CRC_OFFSET)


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
                    inode_count: int, data_start: int, bitmap_crc: int,
                    journal_start: int, journal_blocks: int) -> bytes:
    block = bytearray(BLOCK_SIZE)
    block[:8] = SUPER_MAGIC
    struct.pack_into("<HHI", block, 8, VERSION, 128, BLOCK_SIZE)
    struct.pack_into("<QQQQQQQQ", block, 16,
                     total_blocks, 1, bitmap_blocks, 1 + bitmap_blocks,
                     inode_blocks, data_start, total_blocks - 1, inode_count)
    struct.pack_into("<IIQ", block, 80, 1, INODE_SIZE, data_start)
    struct.pack_into("<Q", block, 96, FEATURE_REDO_JOURNAL)
    struct.pack_into("<I", block, 108, bitmap_crc)
    struct.pack_into("<QQ", block, 112, journal_start, journal_blocks)
    return seal(block, SUPER_CRC_OFFSET)


def make_inode(root_dir_block: int) -> bytes:
    inode = bytearray(INODE_SIZE)
    inode[:4] = INODE_MAGIC
    struct.pack_into("<HHIIIIIIQQQQ", inode, 4,
                     VERSION, 2, 0, 0o755, 0, 0, 2, 1,
                     BLOCK_SIZE, 1, root_dir_block, 1)
    return seal(inode, INODE_CRC_OFFSET)


def make_file_inode(size: int, extent_start: int, extent_blocks: int) -> bytes:
    inode = bytearray(INODE_SIZE)
    inode[:4] = INODE_MAGIC
    extent_count = 1 if extent_blocks else 0
    struct.pack_into("<HHIIIIIIQQQQ", inode, 4,
                     VERSION, 1, 0, 0o644, 0, 0, 1, extent_count,
                     size, 1, extent_start, extent_blocks)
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


def layout_for(image_size: int, with_journal: bool = True) -> dict[str, int]:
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
    journal_start = root_dir_block + 1 if with_journal else 0
    journal_blocks = JOURNAL_BLOCKS if with_journal else 0
    file_data_start = journal_start + journal_blocks if with_journal else root_dir_block + 1
    backup = total - 1
    if file_data_start >= backup:
        raise AFSError("image is too small for AFS metadata")
    return {
        "total_blocks": total,
        "bitmap_start": 1,
        "bitmap_blocks": bitmap_blocks,
        "inode_start": inode_start,
        "inode_blocks": inode_blocks,
        "data_start": data_start,
        "root_dir_block": root_dir_block,
        "journal_start": journal_start,
        "journal_blocks": journal_blocks,
        "file_data_start": file_data_start,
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
            reserved.append(layout["root_dir_block"])
            reserved.extend(range(layout["journal_start"],
                                  layout["journal_start"] + layout["journal_blocks"]))
            reserved.append(layout["backup_superblock"])
            for block_number in reserved:
                bitmap[block_number >> 3] |= 1 << (block_number & 7)
            bit_capacity = len(bitmap) * 8
            for block_number in range(layout["total_blocks"], bit_capacity):
                bitmap[block_number >> 3] |= 1 << (block_number & 7)
            superblock = make_superblock(
                layout["total_blocks"], layout["bitmap_blocks"],
                layout["inode_blocks"], layout["inode_count"], layout["data_start"],
                zlib.crc32(bitmap) & 0xFFFFFFFF,
                layout["journal_start"], layout["journal_blocks"])
            journal_header = make_journal_header(sequence=0, state=0, targets=[])
            image.seek(0)
            image.write(superblock)
            image.seek(layout["bitmap_start"] * BLOCK_SIZE)
            image.write(bitmap)

            image.seek(layout["inode_start"] * BLOCK_SIZE)
            image.write(make_inode(layout["root_dir_block"]))
            image.seek(layout["root_dir_block"] * BLOCK_SIZE)
            image.write(make_directory())
            image.seek(layout["journal_start"] * BLOCK_SIZE)
            image.write(journal_header)
            image.write(journal_header)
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
    if features not in (0, FEATURE_REDO_JOURNAL):
        raise AFSError(f"{where}: unsupported feature flags 0x{features:x}")
    journal_start, journal_blocks = struct.unpack_from("<QQ", block, 112)
    if features == FEATURE_REDO_JOURNAL:
        expected = layout_for(image_size, with_journal=True)
        if (journal_start != expected["journal_start"] or
                journal_blocks != expected["journal_blocks"]):
            raise AFSError(f"{where}: invalid redo journal location")
    else:
        if journal_start != 0 or journal_blocks != 0:
            raise AFSError(f"{where}: journal fields set without the journal feature")
        expected = layout_for(image_size, with_journal=False)
    if root_inode != 1 or inode_size != INODE_SIZE:
        raise AFSError(f"{where}: unsupported root inode or inode size")
    if layout["total_blocks"] * BLOCK_SIZE != image_size:
        raise AFSError(f"{where}: image length does not match declared block count")
    for key in ("total_blocks", "bitmap_start", "bitmap_blocks", "inode_start",
                "inode_blocks", "data_start", "backup_superblock", "inode_count"):
        expected_value = expected[key]
        if layout.get(key) != expected_value:
            raise AFSError(f"{where}: invalid {key}")
    if root_dir_block != expected["root_dir_block"]:
        raise AFSError(f"{where}: invalid root directory location")
    return {**layout, **{"journal_start": journal_start,
                         "journal_blocks": journal_blocks,
                         "file_data_start": expected["file_data_start"]},
            "root_inode": root_inode, "inode_size": inode_size,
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

        journal_state = 0
        journal_sequence = 0
        if layout["journal_blocks"]:
            headers = [read_block(image, layout["journal_start"] + index) for index in range(2)]
            valid_headers = []
            for journal in headers:
                try:
                    check_crc(journal, JOURNAL_HEADER_CRC_OFFSET, "journal header")
                except AFSError:
                    continue
                if journal[:8] == JOURNAL_MAGIC and struct.unpack_from("<I", journal, 8)[0] == 1:
                    valid_headers.append(journal)
            if not valid_headers:
                raise AFSError("journal header: both copies are invalid")
            journal = max(valid_headers, key=lambda item: (
                struct.unpack_from("<Q", item, 16)[0],
                struct.unpack_from("<I", item, 12)[0] == 0))
            journal_state = struct.unpack_from("<I", journal, 12)[0]
            journal_sequence = struct.unpack_from("<Q", journal, 16)[0]
            target_count = struct.unpack_from("<I", journal, 24)[0]
            if journal_state != 0 or target_count != 0:
                raise AFSError("journal has a pending transaction; mount it to recover")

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
        reserved.append(layout["root_dir_block"])
        reserved.extend(range(layout["journal_start"],
                              layout["journal_start"] + layout["journal_blocks"]))
        reserved.append(layout["backup_superblock"])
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
                entry_size != DIR_ENTRY_SIZE or
                not 2 <= entry_count <= DIR_ENTRY_COUNT):
            raise AFSError("root directory: unsupported header")
        entries = []
        for index in range(entry_count):
            offset = DIR_HEADER_SIZE + index * DIR_ENTRY_SIZE
            inode_id, entry_kind, name_length = struct.unpack_from("<IBB", directory, offset)
            if name_length == 0 or name_length > 56:
                raise AFSError("root directory: invalid entry name length")
            name = directory[offset + 8:offset + 8 + name_length]
            entries.append((inode_id, entry_kind, name))
        if entries[:2] != [(1, 2, b"."), (1, 2, b"..")]:
            raise AFSError("root directory: invalid initial entries")
        if entry_count > DIR_ENTRY_COUNT:
            raise AFSError("root directory: too many entries")

        file_inodes = set()
        file_names = set()
        extents = []
        for inode_id, entry_kind, name in entries[2:]:
            if (entry_kind != 1 or inode_id < 2 or inode_id > layout["inode_count"] or
                    b"/" in name or b"\0" in name or name in (b".", b"..")):
                raise AFSError("root directory: invalid file entry")
            if inode_id in file_inodes or name in file_names:
                raise AFSError("root directory: duplicate file entry")
            file_inodes.add(inode_id)
            file_names.add(name)
            inode_offset = layout["inode_start"] * BLOCK_SIZE + (inode_id - 1) * INODE_SIZE
            image.seek(inode_offset)
            inode = image.read(INODE_SIZE)
            if len(inode) != INODE_SIZE or inode[:4] != INODE_MAGIC:
                raise AFSError("file inode: missing or truncated")
            if struct.unpack_from("<I", inode, INODE_CRC_OFFSET)[0] != (
                    zlib.crc32(inode[:INODE_CRC_OFFSET] + bytes(4)) & 0xFFFFFFFF):
                raise AFSError("file inode: checksum mismatch")
            fields = struct.unpack_from("<HHIIIIIIQQQQ", inode, 4)
            (inode_version, kind, flags, mode, uid, gid, links, extent_count,
             file_size, generation, extent_start, extent_blocks) = fields
            wanted_blocks = (file_size + BLOCK_SIZE - 1) // BLOCK_SIZE
            expected_count = 1 if wanted_blocks else 0
            if (inode_version, kind, flags, mode, uid, gid, links, extent_count,
                    generation, extent_blocks) != (
                    VERSION, 1, 0, 0o644, 0, 0, 1, expected_count, 1, wanted_blocks):
                raise AFSError("file inode: unsupported fields")
            if wanted_blocks:
                if (extent_start < layout["file_data_start"] or
                        extent_start + extent_blocks > layout["backup_superblock"]):
                    raise AFSError("file inode: extent is outside the data area")
                for block_number in range(extent_start, extent_start + extent_blocks):
                    if not (bitmap[block_number >> 3] & (1 << (block_number & 7))):
                        raise AFSError("file inode: extent contains a free block")
                extent = (extent_start, extent_start + extent_blocks)
                if any(extent[0] < previous[1] and extent[1] > previous[0]
                       for previous in extents):
                    raise AFSError("file inode: overlapping extents")
                extents.append(extent)
            elif extent_start != 0:
                raise AFSError("file inode: empty file has an extent")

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
            "file_count": len(entries) - 2,
            "journal_state": journal_state,
            "journal_sequence": journal_sequence,
        }


def put_file(image_path: Path, name: str, source_path: Path) -> dict[str, int]:
    try:
        name_bytes = name.encode("utf-8")
    except UnicodeEncodeError as exc:
        raise AFSError("file name must be valid UTF-8") from exc
    if (not name_bytes or len(name_bytes) > 56 or name in (".", "..") or
            "/" in name or "\0" in name):
        raise AFSError("file name must be 1..56 UTF-8 bytes without '/'")
    source_info = source_path.stat()
    if not stat.S_ISREG(source_info.st_mode):
        raise AFSError("source must be a regular file")
    try:
        image_info = image_path.lstat()
    except OSError as exc:
        raise AFSError(f"cannot inspect AFS target: {exc}") from exc
    if not stat.S_ISREG(image_info.st_mode):
        raise AFSError("AFS target must be a regular file, not a symlink or device")
    if os.path.samefile(image_path, source_path):
        raise AFSError("source and AFS image must be different files")
    source_size = source_info.st_size

    # Validate the target before opening it for mutation, then refuse symlink paths.
    report = inspect_image(image_path)
    fd = os.open(image_path, os.O_RDWR | getattr(os, "O_NOFOLLOW", 0))
    with os.fdopen(fd, "r+b") as image:
        if not stat.S_ISREG(os.fstat(image.fileno()).st_mode):
            raise AFSError("AFS target must be a regular file")
        image.seek(0)
        layout = parse_superblock(read_block(image, 0), report["image_size"], "primary superblock")
        bitmap_size = layout["bitmap_blocks"] * BLOCK_SIZE
        image.seek(layout["bitmap_start"] * BLOCK_SIZE)
        bitmap = bytearray(image.read(bitmap_size))
        if zlib.crc32(bitmap) & 0xFFFFFFFF != layout["bitmap_crc"]:
            raise AFSError("bitmap changed while preparing update")

        image.seek(layout["root_dir_block"] * BLOCK_SIZE)
        directory = bytearray(read_block(image, layout["root_dir_block"]))
        entry_count = struct.unpack_from("<I", directory, 8)[0]
        if entry_count >= DIR_ENTRY_COUNT:
            raise AFSError("root directory has no free entry")
        for index in range(2, entry_count):
            offset = DIR_HEADER_SIZE + index * DIR_ENTRY_SIZE
            existing_length = directory[offset + 5]
            existing_name = bytes(directory[offset + 8:offset + 8 + existing_length])
            if existing_name == name_bytes:
                raise AFSError("a file with that name already exists")

        occupied_inodes = set()
        for index in range(2, entry_count):
            offset = DIR_HEADER_SIZE + index * DIR_ENTRY_SIZE
            occupied_inodes.add(struct.unpack_from("<I", directory, offset)[0])
        inode_id = next((candidate for candidate in range(2, layout["inode_count"] + 1)
                         if candidate not in occupied_inodes), None)
        if inode_id is None:
            raise AFSError("inode table is full")

        blocks_needed = (source_size + BLOCK_SIZE - 1) // BLOCK_SIZE
        extent_start = 0
        if blocks_needed:
            run_start = layout["file_data_start"]
            run_length = 0
            for block_number in range(run_start, layout["backup_superblock"]):
                allocated = bitmap[block_number >> 3] & (1 << (block_number & 7))
                if allocated:
                    run_length = 0
                    continue
                if run_length == 0:
                    run_start = block_number
                run_length += 1
                if run_length == blocks_needed:
                    extent_start = run_start
                    break
            if extent_start == 0:
                raise AFSError("no contiguous free extent can hold the source file")
            for block_number in range(extent_start, extent_start + blocks_needed):
                bitmap[block_number >> 3] |= 1 << (block_number & 7)

            image.seek(extent_start * BLOCK_SIZE)
            zero_block = bytes(BLOCK_SIZE)
            for _ in range(blocks_needed):
                image.write(zero_block)
            image.seek(extent_start * BLOCK_SIZE)
            remaining = source_size
            with source_path.open("rb") as source:
                while remaining:
                    chunk = source.read(min(1024 * 1024, remaining))
                    if not chunk:
                        raise AFSError("source changed or was truncated while reading")
                    image.write(chunk)
                    remaining -= len(chunk)
                if source.read(1):
                    raise AFSError("source changed size while reading")

        inode = make_file_inode(source_size, extent_start, blocks_needed)
        inode_offset = layout["inode_start"] * BLOCK_SIZE + (inode_id - 1) * INODE_SIZE
        image.seek(inode_offset)
        image.write(inode)

        entry_offset = DIR_HEADER_SIZE + entry_count * DIR_ENTRY_SIZE
        struct.pack_into("<IBB", directory, entry_offset, inode_id, 1, len(name_bytes))
        directory[entry_offset + 8:entry_offset + 8 + len(name_bytes)] = name_bytes
        struct.pack_into("<I", directory, 8, entry_count + 1)
        directory = bytearray(seal(directory, DIR_CRC_OFFSET))
        image.seek(layout["root_dir_block"] * BLOCK_SIZE)
        image.write(directory)
        image.seek(layout["bitmap_start"] * BLOCK_SIZE)
        image.write(bitmap)

        bitmap_crc = zlib.crc32(bitmap) & 0xFFFFFFFF
        superblock = bytearray(read_block(image, 0))
        struct.pack_into("<I", superblock, 108, bitmap_crc)
        superblock = seal(superblock, SUPER_CRC_OFFSET)
        image.seek(layout["backup_superblock"] * BLOCK_SIZE)
        image.write(superblock)
        image.seek(0)
        image.write(superblock)
        image.flush()
        os.fsync(image.fileno())
    return {"inode": inode_id, "size": source_size, "blocks": blocks_needed}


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
    put_parser = commands.add_parser("put", help="add one regular file to an existing AFS image")
    put_parser.add_argument("image", type=Path)
    put_parser.add_argument("name")
    put_parser.add_argument("source", type=Path)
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
        elif args.command == "put":
            print(json.dumps(put_file(args.image, args.name, args.source), sort_keys=True))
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
