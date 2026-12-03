# AFS version 1 disk format

AFS (AETHER File System) v1 is an initial on-disk format for disposable disk images. Host tools format, populate, inspect, and check images. The kernel can mount AFS read-only from a VirtIO block device, look up files in the root directory, and read bounded byte ranges from a file's single contiguous extent. AFS v1 is not yet a compatibility promise for later releases.

## Geometry and block layout

- Sector size: 512 bytes, matching the current block driver API.
- Filesystem block size: 4096 bytes (eight sectors).
- Image size: at least 1 MiB, at most 1 TiB, and an exact multiple of 4096 bytes.
- Block 0: primary superblock.
- Blocks starting at 1: allocation bitmap. One bit describes one filesystem block; set means allocated. Bits past the declared image end must be set.
- Following blocks: inode table. Inodes are 128 bytes. Capacity is `min(4096, max(64, total_blocks / 8))` rounded up to whole blocks.
- First block after the inode table: root directory data block.
- Last block: backup superblock, byte-identical to block 0.
- Other blocks: file data extents or free space.

The formatter marks block 0, the bitmap, inode table, root directory, and backup superblock allocated. It starts inode numbering at 1; inode 1 is the root directory. AFS v1 stores no partition table and does not preserve a boot sector in the filesystem image. The root directory holds at most 61 regular files plus `.` and `..`; nested directories are not supported.

## Metadata encoding

All integer fields are little-endian. Checksums are CRC-32/ISO-HDLC as provided by Python's `zlib.crc32`, calculated over the full block or inode after treating its checksum field as zero.

The superblock begins with the 8-byte magic `AETHERFS`, version 1, a 128-byte header size, and the 4096-byte block size. It contains total blocks; bitmap start/count; inode-table start/count; data start; backup-superblock location; inode count; root inode ID; inode size; root-directory block; zero feature flags; a 32-bit superblock checksum at byte offset 104; and a CRC-32 of the bitmap at byte offset 108. Unused bytes are zero.

The root inode begins with `AINO`, version 1, directory kind 2, zero flags, mode `0755`, UID/GID 0, two links, size 4096, generation 1, and one extent containing the root-directory block. Its 32-bit checksum is at inode offset 124. A regular file inode uses kind 1, mode `0644`, one link, a byte size, and either one contiguous extent or no extent for an empty file. The initial root directory begins with `ADIR`, version 1, 64-byte entries, and two entries: `.` and `..`, both referring to inode 1. Regular-file entries contain inode ID, type 1, UTF-8 name length, and up to 56 name bytes; `/`, NUL, `.` and `..` are not valid file names. The directory checksum occupies bytes 60–63; the entry array starts at byte 64.

## Host tooling and validation

```sh
python3 tools/afs.py format build/example.afs --size-mib 16
python3 tools/afs.py inspect build/example.afs
python3 tools/afs.py check build/example.afs
python3 tools/afs.py put build/example.afs notes.txt ./notes.txt
make afs-test
make afs-mount-test
```

`format` creates a new regular file exclusively and refuses to replace an existing path, including a symlink. `put` first checks that its target is a valid regular-file AFS image, refuses symlinks, devices, duplicate names, and non-contiguous capacity failures, then writes one file and updates the inode, directory, bitmap, and checksums. It mutates the image in place and is not crash-atomic; keep a disposable copy. `inspect` and `check` validate both superblocks, metadata placement/checksums, root-directory entries, file inode fields, and extent bounds/allocation. `make afs-mount-test` boots BIOS QEMU with a formatted image and a 9,000-byte test file, verifies lookup and reads across block boundaries, loads two copies of an AEX v1 program from AFS, checks initialized data and zeroed BSS in ring 3, rejects a checksum-damaged AEX image, then corrupts a second image's superblock and requires kernel rejection. The kernel mount supports up to 4 GiB though host tools can create images up to 1 TiB. Host tests use temporary regular files and exercise truncation, metadata corruption, file insertion, and extent allocation.

AFS v1 has no kernel file creation, block allocation, free-space mutation, journal, copy-on-write, crash recovery, or power-loss guarantee. Kernel reads support root-level regular files with a single contiguous extent and one synchronous device request stream; nested directories and concurrent access are absent. The host `put` tool is not crash-atomic. Kernel writes and filesystem crash-consistency checks remain later milestones.
