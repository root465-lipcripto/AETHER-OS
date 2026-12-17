# UEFI system disk

`make system-disk` builds a disposable GPT disk image at
`build/AETHER-system.raw`. It contains a FAT32 EFI System Partition with
`EFI/BOOT/BOOTX64.EFI` and `AETHER/KERNEL.BIN`, followed by the AFS partition
with the desktop, services and applications. The build replaces the previous
generated image. No physical device is opened.

The ESP uses the standard UEFI partition type and fallback boot path.
The loader reads the kernel from its own filesystem and validates the image
header and checksum before handing control to the kernel. The checksum detects
accidental corruption and provides no signature or authenticity guarantee.

## Boot volume selection

The loader passes the GPT ESP's unique partition GUID in boot-info v5. The
kernel probes supported VirtIO and NVMe PCI controllers using reads, checks
their GPT layouts and selects the device containing that ESP and one AFS
partition. A rejected probe is reset before its DMA memory is released.
Duplicate matching ESPs are ambiguous and cause selection to fail. Recovery
also revalidates the selected volume and device identity.

This selection currently covers the first active namespace of each NVMe
controller. Other storage transports and multiple namespaces per controller
are not supported. A standalone FAT boot image without a GPT hard-drive node
continues to use the development volume selection path.

## Verification

`make system-disk-qemu-test` builds the system image, boots it directly under
OVMF using VirtIO and NVMe, and exercises the desktop through QMP. Additional
boots use disposable AFS volumes and unrelated disks to verify selection,
persistent writes, remount, and preservation of all bytes outside AFS. The
suite checks duplicate ESP rejection and rejects missing or damaged kernels
before kernel entry.

To assemble a disk from existing images, use the following command with a new
output path.

```sh
python3 tools/system_disk.py build/AETHER-UEFI.img build/AETHER-desktop.afs build/new-system.raw
```

The tool accepts regular input files and creates a new output by default.
`--replace` explicitly permits replacing a regular output file. The default
system image uses 512-byte logical sectors. `make system-disk-4k` builds
`build/AETHER-system-4k.raw` with a 4096-byte FAT32 ESP and GPT sectors.
Use `make system-disk-4k-qemu-test` to verify direct NVMe boot, AFS writes,
remount and preservation of bytes outside AFS. The 4 KiB ESP has a 300 MiB
logical size to accommodate FAT32. The generated image uses sparse files
where supported by the host filesystem.

To assemble an image with an existing matching ESP, pass `--logical-size 4096`.
The tool checks the ESP's sector size. BIOS still uses the separate bootstrap
image. Native BIOS boot from this GPT image, Secure Boot signing, an
interactive installer and physical hardware
validation remain open. Do not write the development image to a disk with
valuable data.

The layout follows the [UEFI media specification](https://uefi.org/specs/UEFI/2.11/13_Protocols_Media_Access.html)
and [boot manager specification](https://uefi.org/specs/UEFI/2.10/03_Boot_Manager.html).
