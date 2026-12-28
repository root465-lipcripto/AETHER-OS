# AFS version 1 disk format

AFS (AETHER File System) v1 is an initial on-disk format for development images. Host tools format, populate, inspect, and check images. The kernel mounts AFS and supports journaled file and directory operations. AFS v1 is not a compatibility promise for later releases.

## Geometry and block layout

- Sector size: 512 bytes; filesystem block size: 4096 bytes (eight sectors).
- Image size: at least 1 MiB, at most 1 TiB in host tools, and an exact multiple of 4096 bytes.
- Block 0: primary superblock.
- Blocks starting at 1: allocation bitmap. A set bit means allocated. Bits past the declared image end must be set.
- Following blocks: inode table. Inodes are 128 bytes. Capacity is `min(4096, max(64, total_blocks / 8))`, rounded up to whole blocks.
- First block after the inode table: root-directory data block.
- Journaled images reserve 40 blocks after the root directory: two alternating header blocks followed by 38 redo payload blocks. File data starts after the journal.
- Last block: backup superblock, byte-identical to block 0.

The formatter marks the superblocks, bitmap, inode table, root directory, and journal as allocated. Inode 1 is the root directory. AFS has no partition table and does not preserve a boot sector in the filesystem image. Each directory holds at most 61 entries plus `.` and `..`. Paths may contain up to 16 components.

## Metadata encoding and journal

All integer fields are little-endian. Checksums are CRC-32/ISO-HDLC, calculated over the full block or inode after treating its checksum field as zero.

The superblock starts with `AETHERFS`, version 1, a 128-byte header size, and the 4096-byte block size. It contains total blocks; bitmap and inode-table locations; data start; backup-superblock location; inode count; root inode ID; inode size; root-directory block; feature flags at offset 96; superblock checksum at offset 104; bitmap CRC-32 at offset 108; and journal start/count at offsets 112/120. Feature bit 0 enables the redo journal. Bit 1 enables directory entries referring to additional directory inodes. Feature-zero legacy images remain read-only. Unknown feature combinations are rejected.

Each journal header contains `AFSJNL1\0`, version, state, sequence, target count, target block numbers, payload CRC-32 values, and a header CRC-32 at offset 500. The header copies alternate by sequence. The newest valid header is selected; a clean header wins a same-sequence tie with a prepared header. Both copies are made clean before another transaction begins, preserving a clean record while new payloads and a prepared header are written.

Kernel updates write new file data and copies of changed non-root directories to free extents and flush them first. The kernel then writes and flushes redo payload blocks, writes and flushes a prepared header, applies the metadata blocks, flushes them, and writes clean headers. Mount replays a valid prepared transaction before checking the bitmap and root metadata. A transaction can touch bitmap blocks, multiple inode-table blocks, the root directory, and both superblocks. Writes require a block backend with flush support. Copy-on-write keeps previous extents allocated until the new metadata is committed.

The root inode starts with `AINO`, version 1, directory kind 2, zero flags, mode `0755`, UID/GID 0, two links, size 4096, generation 1, and one extent containing the root-directory block. Its checksum is at inode offset 124. A regular file inode uses kind 1, mode `0644`, one link, a byte size, and either one contiguous extent or no extent for an empty file. Each directory starts with `ADIR`, version 1, 64-byte entries, and `.` and `..`, both referring to inode 1 in the root. Entries hold an inode ID, type 1 for files or type 2 for directories, UTF-8 name length, and up to 56 name bytes. Non-root directory inodes reference one directory block and their `..` entry references the parent inode. `/`, NUL, `.` and `..` are not valid names. The directory checksum occupies bytes 60–63; entries start at byte 64.

## Host tooling and validation

```sh
python3 tools/afs.py format build/example.afs --size-mib 16
python3 tools/afs.py inspect build/example.afs
python3 tools/afs.py check build/example.afs
python3 tools/afs.py put build/example.afs notes.txt ./notes.txt
make afs-test
make afs-mount-test
```

`format` creates a new image exclusively and refuses existing paths, including symlinks. Host `put` validates the image, rejects symlinks, devices, duplicate names, and insufficient contiguous space, then updates a file and its metadata in place; it is not crash-atomic, so use a disposable copy. `inspect` and `check` validate both superblocks, journal headers, metadata checksums, directory entries, inode fields, and extent bounds/allocation. `make afs-mount-test` checks BIOS QEMU reads, AEX loading/execution, kernel file creation and replacement across separate boots, host-side data/metadata validation, malformed-image rejection, and recovery from a prepared redo record. The kernel supports images up to 4 GiB; host tools support up to 1 TiB.

Ring-3 syscall ABI v1 exposes bounded root-file reads and create/replace writes when AFS is mounted. Each call transfers at most 64 KiB; writes use the kernel's copy-on-write journal and require a writable block backend with flush support. AFS operation rights are per task. The trusted initial task has global root read/write/execute/rename/delete authority and can delegate global subsets or up to eight filename-scoped capabilities to children; scoped capabilities do not permit directory listing. The original root-name syscalls remain available. Path syscalls support nested entries and files use one contiguous extent. Filesystem metadata and writes are serialized by the kernel lock across CPUs. Ring-3 file reads can block their calling task while data blocks are in flight. File reads coalesce up to four consecutive 4 KiB blocks into one 16 KiB VirtIO request; shorter single-block reads can use the driver’s next-block read-ahead cache. MSI-X completions wake blocked readers, with timer polling on devices without MSI-X. A filesystem generation change while a read is suspended returns `-EAGAIN`, even for an unrelated write. The destination may contain a prefix. Ring-3 writes copy the source into kernel-owned storage and wait task-locally for data-block writes and the first flush. One write transaction owns the filesystem while other AFS operations and executable loads wait. Journal payloads, prepared headers, home metadata and clean headers are written with task-local waits and ordered flushes. Cancellation before the prepared header is submitted leaves the old file intact. After that point, the kernel completes the transaction independently of the caller. An I/O error can leave the outcome uncertain. The next filesystem operation remounts and replays the journal before proceeding. Root directory and inode lookups and metadata staging use the mounted metadata cache. Nested directory blocks are read synchronously. Mount and recovery and kernel-only file data I/O remain synchronous. The QEMU prepared-record recovery tests and VirtIO and NVMe flush paths pass, but physical-disk and real power-loss behavior have not been tested. This remains a development format, not a general-purpose storage system.

## Transaction scheduling and recovery

The write path first writes and flushes new data blocks. It then stages the
metadata, writes and flushes the redo payloads, writes and flushes a prepared
header, writes and flushes the home blocks, and clears each header with a flush
after each write. In-memory allocation state is published only after the final
flush. Other filesystem operations wait while the transaction owns AFS.

If the caller exits before the prepared header is submitted, the kernel
cancels the write. Newly written blocks remain unallocated. Once the prepared
header may have reached the device, the kernel retains the transaction and
finishes it using the timer. An error during publication makes AFS unavailable
until the next operation successfully remounts and replays the journal. A
failed or interrupted syscall can therefore have committed its changes.

A damaged primary superblock can be recovered from the backup when a valid
prepared journal record is present and replay restores the primary. A damaged
primary with a clean journal is still rejected. Physical power-loss behavior
remains unverified.

Run `make journal-async-qemu-test` to inject a failure after each write or
flush phase, exercise caller termination during publication, and boot with a
damaged primary and a prepared redo record. It also terminates QEMU at
selected on-disk journal states and checks that the kernel finishes a detached
transaction when the last user task exits. The test checks the resulting
files and validates the AFS image on the host. QEMU process termination does
not establish physical power-loss durability.

## Mounted metadata cache

Mount reads the root directory and the complete inode table into kernel memory.
The inode table is bounded to 4096 entries, using at most 512 KiB, plus one
4 KiB directory block. The allocation bitmap was already resident. Root lookups,
listing and write staging use these copies without issuing disk reads. Nested directory traversal reads each directory block synchronously under the kernel lock.

After the final journal flush, the kernel publishes the changed inode and
directory blocks together with the allocation bitmap. An interrupted or
uncertain transaction is recovered from disk and the cache is rebuilt on
remount. The mounted device must be exclusively owned by AETHER. External
changes to the image while mounted are unsupported.

`make afs-test` includes a counted file-backed device test that checks
root metadata operations issue no reads after mounting, updates in multiple inode
blocks, and remount after a failed mount attempt. Mount and recovery still
perform synchronous device I/O.

## Renaming root files

`AFS_RENAME` changes the name of an existing root entry. It preserves the
inode, extent and file contents. Each name requires write or rename authority. The
destination must not exist, including when it equals the source. The operation
does not move directories or replace existing files.

The directory block and both superblocks participate in one journal
transaction. The kernel publishes the cached directory after the final flush.
As with writes, an error after the prepared record can leave the outcome
uncertain until the next filesystem operation replays the journal.

The initial shell accepts `rename OLD NEW` for names without spaces.
`make afs-rename-qemu-test` checks BIOS and UEFI boots, scoped permissions,
invalid names, collisions, the shell command and persistence across reboots.
The host verifies the resulting AFS images. Physical power-loss behavior
remains untested.

## Directory paths

The path interface accepts absolute paths and paths relative to the volume
root. The root is `/`. Other paths contain 1–16 components of 1–56 bytes
each. Empty components, trailing slashes, ASCII control bytes, `.` and
`..` are rejected by the path interface and host writer.
Host tools encode names as UTF-8. The kernel treats names as bytes.

`AFS_PATH_LIST` returns one name per line and appends `/` to directory
names. `AFS_PATH_READ` reads a regular file. `AFS_MKDIR` creates one
directory whose parent already exists. `AFS_PATH_WRITE` creates or
replaces a regular file. `AFS_PATH_RENAME` renames or moves entries between
directories without replacing an existing destination. A directory move
validates its subtree, updates its parent entry, and rejects cycles and paths
exceeding the depth limit. `AFS_PATH_DELETE` removes files and empty directories and
returns `-ENOTEMPTY` for a nonempty directory. Deleted blocks are not
securely erased.

Path operations accept global rights or an exact-path capability for the
corresponding operation. Listing and directory creation require global rights.
Existing filename-scoped rights also match their root-level path.
The shell supports `ls [PATH]`, `cat PATH`, `mkdir PATH`,
`rename OLD NEW` and `rm PATH` for names without spaces. Executable
loading remains limited to root-level names.

The host tool can populate a disposable image before boot.

```sh
python3 tools/afs.py format build/example.afs --size-mib 16
python3 tools/afs.py mkdir build/example.afs documents
python3 tools/afs.py mkdir build/example.afs documents/notes
python3 tools/afs.py put build/example.afs documents/notes/hello.txt ./notes.txt
python3 tools/afs.py check build/example.afs
```

Host updates are in-place and are not crash-atomic. Do not modify an image
while it is mounted. Kernel updates copy non-root parent directories to free
blocks and publish their inode pointers and allocation bitmap in the same
redo transaction. Directory traversal currently performs synchronous block
reads under the kernel lock.

`make afs-path-qemu-test` checks nested reads, listing, creation,
replacement, moves, deletion, permission denial and remount under BIOS and
UEFI. `make afs-path-fault-qemu-test` injects failures before preparation
and while applying the first home block for directory creation, file
creation, cross-directory file and directory moves, and deletion. It verifies retry or replay
and validates the volume after reboot. Physical power-loss behavior remains
unverified.

`make afs-rename-fault-test` injects failures while writing the journal
payload and while applying the first home block. It checks that the first
case leaves the source available for retry and that the second replays the
prepared record. Both cases run under BIOS and UEFI.

## Deleting root files

`AFS_DELETE` removes the directory entry, clears its inode and releases its
allocated extent in one journal transaction. The kernel publishes the new
metadata after the final flush. Deletion requires a separate delete right,
which can be restricted to a filename. The former data blocks are available
for reuse and are not securely erased.

The shell accepts `rm FILE` and Files provides a confirmation dialog.
`make afs-delete-qemu-test` checks permissions, empty files, remount and
replacement allocation under BIOS and UEFI. `make afs-delete-fault-test`
injects failures before and after the prepared record and checks retry and
recovery. Physical power-loss behavior remains untested.
