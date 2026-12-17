# Preparing an AMD hardware test

The generated system image supports a disposable boot-media test. No
physical AMD machine has been validated yet. The image verifier accepts
regular files only and never writes to a block device.

## Build and verify

Run the following from the repository root.

```sh
make system-disk
python3 tools/verify_system_disk.py build/AETHER-system.raw --manifest build/AETHER-system-manifest.json
```

The manifest path must be new. The verifier checks both GPT headers and
partition tables, partition bounds, the FAT filesystem, the x86-64 EFI
application, the kernel header and checksum, the AFS metadata and
`init.aex`. On a BIOS-capable image it also checks that the embedded kernel
matches the EFI kernel. It reports SHA-256 digests for the image and its
partitions. It requires `fsck.fat` and `mcopy` from dosfstools and mtools.
The kernel checksum detects corruption and provides no signature or
authenticity guarantee.

Run `make system-disk-qemu-test` and `make bios-system-disk-qemu-test` for
the emulated boot and storage checks. Set `AETHER_QEMU_CPU=EPYC-v4` to
exercise QEMU's AMD CPU profile. The 4 KiB image from
`make system-disk-4k` supports UEFI only.

## Physical test procedure

1. Choose expendable removable media. Record the device model, serial number,
   capacity and logical sector size. Check the host's mounted volumes and
   confirm the selected device is not the system disk.
2. Back up any data on the selected media to a different disk. Verify the
   backup before writing. A raw image replaces the partition table and
   existing contents of the target.
3. Re-identify the exact removable device immediately before using an
   imaging utility. Obtain explicit authorization for that device and image.
   The repository tools do not perform this write.
4. After writing, read back the image-length prefix from the selected media
   into a regular file and compare its SHA-256 with the manifest. Stop if it
   differs. Safely eject the media.
5. Boot using the firmware's one-time boot menu. The EFI application is
   unsigned, so Secure Boot may prevent startup. Record the firmware settings
   used and restore any changed settings after testing.
6. Capture serial output where available and record what was visible on the
   display. Test keyboard, pointer, storage persistence and network only
   when the required hardware is present. Restore the media from the
   verified backup if needed.

## Evidence to retain

Record the date, image SHA-256, CPU model, motherboard and firmware version,
boot mode, memory size, storage controller, sector size and observed results.
Keep serial logs and photographs or screenshots with the test note. Mark
each result as observed, failed or untested. A successful test on one
machine establishes evidence for that configuration only.
