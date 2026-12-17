#!/usr/bin/env python3
"""Verify an AETHER GPT image in a regular file. Never opens a device for writing."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import tempfile
import uuid
import zlib

import afs
import aex
import gpt

CHUNK = 1024 * 1024
HEADER = struct.Struct("<8sIIIIQQQQ16sQIII")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_at(image, offset, length):
    image.seek(offset)
    data = image.read(length)
    require(len(data) == length, "truncated image")
    return data


def checksum(data):
    return zlib.crc32(data) & 0xffffffff


def read_header(image, logical, lba, last):
    raw = read_at(image, lba * logical, logical)
    (magic, revision, size, crc, reserved, current, alternate, first_usable,
     last_usable, disk_id, table_lba, count, entry_size, table_crc) = HEADER.unpack_from(raw)
    require(magic == b"EFI PART" and revision == 0x10000 and size == HEADER.size and reserved == 0,
            "unsupported GPT header")
    header = bytearray(raw[:size])
    struct.pack_into("<I", header, 16, 0)
    require(checksum(header) == crc, "GPT header checksum mismatch")
    require(current == lba and alternate == (last if lba == 1 else 1), "invalid GPT header locations")
    require(count == gpt.ENTRIES and entry_size == gpt.ENTRY_SIZE, "unsupported GPT entry table")
    table_blocks = count * entry_size // logical
    require(table_lba == (2 if lba == 1 else last - table_blocks), "invalid GPT table location")
    require(2 + table_blocks <= first_usable <= last_usable < last - table_blocks,
            "invalid GPT usable range")
    table = read_at(image, table_lba * logical, count * entry_size)
    require(checksum(table) == table_crc, "GPT table checksum mismatch")
    return (first_usable, last_usable, disk_id, table)


def partitions(image, size):
    candidates = [n for n in (512, 4096) if size % n == 0 and size >= n * 68 and
                  read_at(image, n, 8) == b"EFI PART"]
    require(len(candidates) == 1, "cannot determine GPT logical sector size")
    logical = candidates[0]
    last = size // logical - 1
    mbr = read_at(image, 0, 512)
    require(mbr[510:512] == b"\x55\xaa" and mbr[450] == 0xee, "invalid protective MBR")
    primary = read_header(image, logical, 1, last)
    backup = read_header(image, logical, last, last)
    require(primary == backup, "primary and backup GPT disagree")
    first, final, disk_id, table = primary
    require(any(disk_id), "empty disk GUID")
    entries, ids = [], set()
    for offset in range(0, len(table), gpt.ENTRY_SIZE):
        entry = table[offset:offset + gpt.ENTRY_SIZE]
        if not any(entry[:16]):
            continue
        kind = uuid.UUID(bytes_le=entry[:16])
        identity = uuid.UUID(bytes_le=entry[16:32])
        start, end, flags = struct.unpack_from("<QQQ", entry, 32)
        require(identity.int and identity not in ids, "duplicate or empty partition GUID")
        ids.add(identity)
        require(first <= start <= end <= final, "partition outside GPT usable range")
        require(all(end < p["first_lba"] or start > p["last_lba"] for p in entries),
                "overlapping partitions")
        name = entry[56:128].decode("utf-16-le").split("\0", 1)[0]
        entries.append({"type": str(kind), "id": str(identity), "name": name,
                        "first_lba": start, "last_lba": end, "attributes": flags})
    for kind in (gpt.ESP_TYPE, gpt.AFS_TYPE):
        require(sum(p["type"] == str(kind) for p in entries) == 1, f"expected one {kind} partition")
    require(sum(p["type"] == str(gpt.BIOS_TYPE) for p in entries) <= 1, "duplicate BIOS partition")
    require(all(p["type"] in {str(gpt.ESP_TYPE), str(gpt.AFS_TYPE), str(gpt.BIOS_TYPE)}
                for p in entries), "unexpected partition type")
    return logical, str(uuid.UUID(bytes_le=disk_id)), entries


def copy_partition(image, logical, partition, destination):
    start = partition["first_lba"] * logical
    remaining = (partition["last_lba"] - partition["first_lba"] + 1) * logical
    image.seek(start)
    digest = hashlib.sha256()
    with destination.open("xb") as out:
        while remaining:
            data = image.read(min(CHUNK, remaining))
            require(data, "truncated partition")
            out.write(data)
            digest.update(data)
            remaining -= len(data)
    return digest.hexdigest()


def verify_kernel(data):
    magic = b"AETHKERN"
    offset = data.find(magic)
    require(offset >= 0 and data.find(magic, offset + 1) < 0 and offset + 56 <= len(data),
            "missing or ambiguous kernel header")
    _, version, header_size, arch, flags, size, memory, entry, expected, reserved = struct.unpack_from(
        "<8sIIIIQQQII", data, offset)
    require((version, header_size, arch, flags, size, entry, reserved) ==
            (1, 56, 1, 0, len(data), 0, 0) and memory >= size, "invalid kernel header")
    value = 0x811c9dc5
    for i, byte in enumerate(data):
        if offset + 48 <= i < offset + 52:
            byte = 0
        value = ((value ^ byte) * 0x01000193) & 0xffffffff
    require(value == expected, "kernel checksum mismatch")
    return {"sha256": hashlib.sha256(data).hexdigest(), "bytes": size, "memory_bytes": memory}


def verify_init(path):
    with path.open("rb") as image:
        layout = afs.parse_superblock(afs.read_block(image, 0), path.stat().st_size, "superblock")
        directory = afs.read_block(image, layout["root_dir_block"])
        count = struct.unpack_from("<I", directory, 8)[0]
        for index in range(2, count):
            at = afs.DIR_HEADER_SIZE + index * afs.DIR_ENTRY_SIZE
            inode_id, kind, length = struct.unpack_from("<IBB", directory, at)
            if directory[at + 8:at + 8 + length] != b"init.aex":
                continue
            require(kind == 1, "init.aex is not a regular file")
            inode = read_at(image, layout["inode_start"] * afs.BLOCK_SIZE +
                            (inode_id - 1) * afs.INODE_SIZE, afs.INODE_SIZE)
            size = struct.unpack_from("<Q", inode, 32)[0]
            start = struct.unpack_from("<Q", inode, 48)[0]
            require(0 < size <= aex.MAX_IMAGE, "invalid init.aex size")
            data = read_at(image, start * afs.BLOCK_SIZE, size)
            aex.validate(data)
            return hashlib.sha256(data).hexdigest()
    raise ValueError("root init.aex is missing")


def verify(path):
    # O_NONBLOCK avoids hanging on a FIFO. O_NOFOLLOW rejects symlink targets.
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | getattr(os, "O_NOFOLLOW", 0))
    with os.fdopen(fd, "rb") as image:
        info = os.fstat(image.fileno())
        require(stat.S_ISREG(info.st_mode), "input must be a regular image file")
        require(0 < info.st_size <= 8 * 1024**3, "image outside supported size limit")
        logical, disk_id, entries = partitions(image, info.st_size)
        copied_bytes = sum((p["last_lba"] - p["first_lba"] + 1) * logical for p in entries)
        require(shutil.disk_usage(path.parent).free >= copied_bytes + 32 * 1024**2,
                "insufficient free space for temporary partition copies")
        with tempfile.TemporaryDirectory(dir=path.parent, prefix=".verify-aether-") as temp:
            work = Path(temp)
            for p in entries:
                kind = uuid.UUID(p["type"])
                length = (p["last_lba"] - p["first_lba"] + 1) * logical
                limits = {gpt.ESP_TYPE: 512 * 1024**2, gpt.AFS_TYPE: 4 * 1024**3,
                          gpt.BIOS_TYPE: 1024**2}
                require(length <= limits[kind], "partition exceeds supported size")
                target = work / {gpt.ESP_TYPE: "esp.img", gpt.AFS_TYPE: "afs.img",
                                 gpt.BIOS_TYPE: "bios.img"}[kind]
                p["sha256"] = copy_partition(image, logical, p, target)
            esp = work / "esp.img"
            with esp.open("rb") as stream:
                bpb = read_at(stream, 0, 512)
            require(int.from_bytes(bpb[11:13], "little") == logical and bpb[510:512] == b"\x55\xaa",
                    "invalid ESP sector size or signature")
            subprocess.run(["fsck.fat", "-n", esp], check=True, stdout=subprocess.DEVNULL)
            for source, name in (("::/EFI/BOOT/BOOTX64.EFI", "boot.efi"),
                                 ("::/AETHER/KERNEL.BIN", "kernel.bin")):
                subprocess.run(["mcopy", "-i", esp, source, work / name], check=True,
                               stdout=subprocess.DEVNULL)
            boot = (work / "boot.efi").read_bytes()
            require(len(boot) >= 64 and boot[:2] == b"MZ", "invalid EFI executable")
            pe = struct.unpack_from("<I", boot, 0x3c)[0]
            require(pe + 6 <= len(boot) and boot[pe:pe + 4] == b"PE\0\0" and
                    struct.unpack_from("<H", boot, pe + 4)[0] == 0x8664, "EFI executable is not x86-64")
            require((work / "kernel.bin").stat().st_size <= 16 * 1024**2, "kernel is too large")
            kernel = (work / "kernel.bin").read_bytes()
            kernel_info = verify_kernel(kernel)
            volume = afs.inspect_image(work / "afs.img")
            init_digest = verify_init(work / "afs.img")
            if (work / "bios.img").exists():
                require(logical == 512 and read_at(image, 510, 2) == b"\x55\xaa",
                        "invalid BIOS disk")
                require(kernel in (work / "bios.img").read_bytes(), "BIOS and UEFI kernels differ")
        image.seek(0)
        digest = hashlib.sha256()
        while chunk := image.read(CHUNK):
            digest.update(chunk)
        return {"format": "AETHER GPT image verification v1", "bytes": info.st_size,
                "sha256": digest.hexdigest(), "logical_sector_bytes": logical, "disk_id": disk_id,
                "partitions": entries, "kernel": kernel_info,
                "efi_sha256": hashlib.sha256(boot).hexdigest(),
                "init_sha256": init_digest,
                "afs": {key: volume[key] for key in ("file_count", "directory_count", "journal_state")}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--manifest", type=Path, help="create a new JSON manifest, refusing existing paths")
    args = parser.parse_args()
    try:
        result = json.dumps(verify(args.image), indent=2, sort_keys=True) + "\n"
        if args.manifest:
            with args.manifest.open("x", encoding="utf-8") as out:
                out.write(result)
        print(result, end="")
    except (OSError, ValueError, subprocess.CalledProcessError, afs.AFSError) as exc:
        parser.exit(1, f"verification failed: {exc}\n")


if __name__ == "__main__":
    main()
