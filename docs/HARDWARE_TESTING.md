# Preparing an AMD hardware test

The generated system image supports a disposable boot-media test. No
bare-metal boot on an AMD machine has been validated yet. The image verifier
accepts regular files only and never writes to a block device.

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

On 2026-12-27, `make system-disk-qemu-test bios-system-disk-qemu-test`
passed using the local QEMU bundle. The GPT system disk booted the desktop
from its own AFS partition through UEFI and BIOS on VirtIO-blk and NVMe. The
suites checked writes/remounts with unrelated disks attached, duplicate ESP
identity rejection and corrupt GPT/kernel rejection. UEFI also rejected
missing or damaged EFI kernels before kernel entry. Desktop icon, launcher,
taskbar and window-control checks passed from the GPT disk in both firmware
modes. `tools/verify_system_disk.py` independently accepted the generated
77,611,520-byte image; its SHA-256 manifest is
[`aether-system-manifest-2026-12-27.json`](/home/ruji/Datos/Codex/2026-11-29/tr/outputs/aether-os/build/aether-system-manifest-2026-12-27.json).

The same day, `make system-disk-4k-qemu-test` passed with OVMF/QEMU. The
UEFI-only GPT image booted the desktop from a 4 KiB-logical-sector NVMe
namespace. It verified AFS writes/remounts and byte-for-byte preservation
outside the AFS partition. The standalone verifier accepted the 324,030,464-
byte image with `logical_sector_bytes: 4096`; its manifest is
[`aether-system-4k-manifest-2026-12-27.json`](/home/ruji/Datos/Codex/2026-11-29/tr/outputs/aether-os/build/aether-system-4k-manifest-2026-12-27.json).

On an AMD Linux host with accessible `/dev/kvm`, run `make host-kvm-test`
with `AETHER_QEMU` pointing to QEMU and, when OVMF is outside its standard
system path, `AETHER_OVMF_CODE` and `AETHER_OVMF_VARS` set to its firmware
files. The test boots BIOS and UEFI images with KVM and `-cpu host,+topoext`,
checks that the guest CPU brand/family/model/stepping match `/proc/cpuinfo`,
and requires four online vCPUs plus the x86-64 baseline. QEMU configures a
virtual two-core/two-thread topology so the AMD TopologyExtensions decoder
also runs. QEMU supplies those guest topology values; this does not prove a
physical core mapping. Disk images use QEMU snapshot mode and the UEFI
variable store is copied under `build/`. This exercises the processor's real
CPU profile through hardware virtualization; it is still a virtual-machine
test and does not validate bare-metal firmware, storage, graphics, USB,
networking, input devices or power behavior.

On 2026-12-27, `make host-kvm-test` passed on the AMD Ryzen Z2 A (family 23,
model 144, stepping 2) using the local QEMU bundle. BIOS and UEFI both
reported the host CPU record, decoded the configured 2x2 AMD topology, brought
four guest CPUs online and completed the kernel baseline checks. This is KVM
evidence only; direct boot on the device remains untested.

The same test passed again on 2026-12-31 with the current BIOS and UEFI build.
Both KVM boots matched the host's Ryzen Z2 A family/model/stepping, reported
AMD TopologyExtensions with the configured 2x2 guest topology, brought four
vCPUs online, and completed the kernel baseline checks. The disk images ran in
QEMU snapshot mode. This confirms the current build against the host CPU
profile through virtualization; it does not verify bare-metal firmware or
physical device drivers.

## Available AMD development host

Host inventory captured read-only on 2026-12-27 with `lscpu`, `lspci -nnk`,
`lsblk`, sysfs DMI identifiers and `uname -sr`:

- ASUS ROG Xbox Ally RC73YA; AMI firmware `RC73YA.318`.
- AMD Ryzen Z2 A, family 23, model 144, stepping 2; 4 cores and 8 online
  logical CPUs. `/dev/kvm` was accessible for the test run.
- Integrated AMD VanGogh graphics, PCI `1002:163f`; Radeon HDA `1002:1640`;
  AMD HD Audio `1022:15e3`.
- AMD USB controllers `1022:162c`, `1022:163b` and `1022:162d`.
- NVMe controller `1d97:2269`, Realtek card reader `10ec:525a`, and MediaTek
  MT7922 Wi-Fi `14c3:0616`.

This inventory is a hardware-selection aid. It does not mean AETHER has
native drivers for these devices. Current direct device-driver coverage is
not established by the KVM test: NVMe is verified only against QEMU devices,
display uses firmware GOP/VBE, networking uses QEMU VirtIO, and USB keyboard
and mouse input are verified only against QEMU xHCI. Initial HDA controller
and codec discovery is verified only against QEMU's emulated codec; PCM audio
and physical AMD audio remain unsupported. Wi-Fi remains unimplemented. No
host block device was opened for writing and no physical boot was attempted.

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
