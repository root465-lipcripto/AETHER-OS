# GPT system disk

`make system-disk` builds the disposable `build/AETHER-system.raw` image.
It supports legacy BIOS and UEFI with 512-byte logical sectors. The build
replaces the previous generated image and never opens a physical device.

The image contains three GPT partitions.

| Partition | Contents |
| --- | --- |
| BIOS boot | AETHER stage 1.5 and the BIOS kernel payload |
| EFI system | FAT32 with `EFI/BOOT/BOOTX64.EFI` and `AETHER/KERNEL.BIN` |
| AFS | Desktop, services and applications |

The BIOS protective MBR loads stage 1.5 from the BIOS boot partition. Stage
1.5 checks the primary and backup GPT headers and entry arrays, then passes
the disk GUID to the kernel. The BIOS payload checks the kernel checksum.
The UEFI loader reads the kernel from its own ESP and passes the ESP
partition GUID. Its checksum detects accidental corruption and provides no
signature or authenticity guarantee.

## Graphics and disk selection

BIOS requests a VBE 2.0 or newer linear 32-bit direct-color mode and prefers
1024×768. The kernel validates the framebuffer handoff. If no suitable mode
is available, boot continues with the serial and legacy console paths.
UEFI uses GOP. The desktop uses the same compositor and hover behavior on
both firmware paths.

The kernel probes supported VirtIO and NVMe controllers using reads and
matches the boot identity against validated GPT layouts. A rejected probe
is reset before its DMA memory is released. Duplicate matching identities
are ambiguous and cause selection to fail. Recovery revalidates the selected
volume and device identity.

The NVMe driver currently covers the first active namespace of each
controller. Other storage transports and multiple namespaces per controller
are unsupported. BIOS boot requires firmware EDD disk access and a BIOS
boot partition within the supported 32-bit LBA range. A standalone FAT boot
image without a GPT hard-drive node continues to use the development
volume selection path.

## Verification

`make bios-system-disk-qemu-test` boots the image under BIOS with VirtIO
and NVMe. It checks VBE, desktop interaction, disk identity, writes and
remounts with unrelated disks, duplicate identities, and independently
damaged primary and backup GPT tables. The desktop test checks icon hover
pixels and application launch and close through QMP.

`make system-disk-qemu-test` boots under OVMF with VirtIO and NVMe and
checks persistence, unrelated and duplicate disks, damaged or missing
kernels, and desktop interaction.

To assemble a new image from existing build files, use a new output path.

```sh
python3 tools/system_disk.py build/AETHER-UEFI.img build/AETHER-desktop.afs build/new-system.raw \
  --bios-mbr build/gpt-boot.bin --bios-stage build/gpt-stage.bin \
  --bios-payload build/stage2.bin
```

Omitting the three BIOS inputs creates a UEFI-only image. The tool accepts
regular input files and creates a new output by default. `--replace`
explicitly permits replacing a regular output file.

`make system-disk-4k` builds `build/AETHER-system-4k.raw` with a 4096-byte
FAT32 ESP and GPT sectors. This image supports UEFI only. Use
`make system-disk-4k-qemu-test` to verify direct NVMe boot, AFS writes,
remount and preservation of bytes outside AFS. The 4 KiB ESP has a 300 MiB
logical size to accommodate FAT32. Generated images use sparse files where
the host filesystem supports them.

Physical firmware enrollment and validation, an interactive installer, and
bare-metal hardware validation remain open. `make secureboot-uefi-image`
builds a signed UEFI image from operator-owned keys; it does not program a
machine's firmware. Do not write the development image to a disk with valuable
data.

For a file-only integrity check and the physical test procedure, see
[Preparing an AMD hardware test](HARDWARE_TESTING.md). The verifier produces
a SHA-256 manifest and rejects device paths. `make system-image-verify-test`
checks valid images and rejection of damaged GPT, AFS and kernel data.

The layout follows the [UEFI media specification](https://uefi.org/specs/UEFI/2.11/13_Protocols_Media_Access.html),
[boot manager specification](https://uefi.org/specs/UEFI/2.10/03_Boot_Manager.html)
and [VBE specification](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf).
