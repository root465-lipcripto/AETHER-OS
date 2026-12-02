# AFS version 1 disk format

AFS (AETHER File System) v1 is an initial on-disk format for disposable disk images. Host tools format, inspect, and check images. The kernel can mount the root metadata read-only from a VirtIO block device and reject malformed metadata; file lookup and file content access are not implemented. AFS v1 is not yet a compatibility promise for later releases.

## Geometry and block layout

- Sector size: 512 bytes, matching the current block driver API.
- Filesystem block size: 4096 bytes (eight sectors).
- Image size: at least 1 MiB, at most 1 TiB, and an exact multiple of 4096 bytes.
- Block 0: primary superblock.
- Blocks starting at 1: allocation bitmap. One bit describes one filesystem block; set means allocated. Bits past the declared image end must be set.
- Following blocks: inode table. Inodes are 128 bytes. Capacity is `min(4096, max(64, total_blocks / 8))` rounded up to whole blocks.
- First block after the inode table: root directory data block.
- Last block: backup superblock, byte-identical to block 0.
- Other blocks: currently free data space.

The formatter marks block 0, the bitmap, inode table, root directory, and backup superblock allocated. It starts inode numbering at 1; inode 1 is the root directory. AFS v1 stores no partition table and does not preserve a boot sector in the filesystem image.

## Metadata encoding

All integer fields are little-endian. Checksums are CRC-32/ISO-HDLC as provided by Python's `zlib.crc32`, calculated over the full block or inode after treating its checksum field as zero.

The superblock begins with the 8-byte magic `AETHERFS`, version 1, a 128-byte header size, and the 4096-byte block size. It contains total blocks; bitmap start/count; inode-table start/count; data start; backup-superblock location; inode count; root inode ID; inode size; root-directory block; zero feature flags; a 32-bit superblock checksum at byte offset 104; and a CRC-32 of the bitmap at byte offset 108. Unused bytes are zero.

The root inode begins with `AINO`, version 1, directory kind 2, zero flags, mode `0755`, UID/GID 0, two links, size 4096, generation 1, and one extent containing the root-directory block. Its 32-bit checksum is at inode offset 124. The initial root directory begins with `ADIR`, version 1, 64-byte entries, and two entries: `.` and `..`, both referring to inode 1. The directory checksum occupies bytes 60–63; the entry array starts at byte 64.

## Host tooling and validation

```sh
python3 tools/afs.py format build/example.afs --size-mib 16
python3 tools/afs.py inspect build/example.afs
python3 tools/afs.py check build/example.afs
make afs-test
make afs-mount-test
```

`format` creates a new regular file exclusively and refuses to replace an existing path, including a symlink. It never formats an existing host file or block device. `inspect` and `check` validate the image length, both superblocks and their equality, metadata placement, bitmap checksum, reservations and tail bits, root inode, root-directory entries, and metadata checksums. `make afs-mount-test` boots BIOS QEMU with a formatted image attached through legacy VirtIO, requires the kernel's read-only mount marker, then corrupts a second disposable image's superblock and requires the kernel rejection marker. Host tests use temporary regular files and exercise truncated images and corrupted superblocks, bitmap, inode, and directory blocks.

AFS v1 has no file lookup/read API, file creation, block allocation, free-space mutation, journal, copy-on-write, crash recovery, or power-loss guarantee. The current kernel check validates root metadata only; bounded file operations and filesystem crash-consistency checks remain later milestones.
