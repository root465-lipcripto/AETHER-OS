# GPT volumes

AETHER can mount an AFS filesystem inside a GPT partition on the selected
VirtIO or NVMe device. Raw AFS images remain supported. The block interface
translates every read, write and prefetch to the selected partition and rejects
requests that cross its boundaries. AFS still sees 512-byte sectors and
requires a partition aligned to 4096 bytes with a size divisible by 4096.

## Selection and validation

The AFS partition type GUID is `2126eaea-99d3-4046-88db-6d907e4c5c6d`.
Exactly one such partition must exist on the selected device. The reader
supports 512-byte and 4096-byte logical blocks and up to 128 entries of
128 bytes each. It validates the protective MBR, both headers and both entry
arrays, including CRC32 values, bounds, overlapping partitions and duplicate
partition IDs. Hybrid MBR layouts are rejected.

Recovery rechecks the disk and partition IDs, start and size before allowing
I/O. Both GPT copies must be valid. The kernel does not repair GPT, select
another partition, mount an EFI system partition or install itself. Keep
exclusive ownership of the device while AETHER is running. A firmware may
independently repair GPT before the kernel starts.

## Create a disposable image

From the repository root, create an AFS image using the existing AFS tools,
then run the following with a new output path.

```sh
python3 tools/gpt.py path/to/afs.raw path/to/new-disk.raw --logical-size 512
```

Use `--logical-size 4096` for a 4 KiB logical-block NVMe namespace. The optional
`--other` argument adds a separate data partition from a regular file.
The tool creates the output exclusively and does not write to physical disks.
The resulting image contains data partitions only. Boot firmware still needs
the separate AETHER boot image.

## Verification

`make gpt-test` exercises valid layouts and malformed headers, tables,
overlapping entries, duplicate IDs and changed identities. `make gpt-qemu-test`
boots disposable images with BIOS and UEFI using VirtIO and NVMe, checks file
writes and remounts, and compares all bytes outside AFS with the original image.
It also tests corrupt GPT rejection and NVMe recovery with unchanged and
changed controller identity.

The layout has been checked against the
[UEFI GPT specification](https://uefi.org/specs/UEFI/2.11/05_GUID_Partition_Table_Format.html).
Physical disks, installation, partition editing and recovery after real power
loss remain unverified.
