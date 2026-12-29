# NVMe PCIe storage

AETHER can mount an AFS volume on an NVMe namespace. The driver discovers
PCI class 01/08/02, maps BAR 0, configures the admin queue, identifies the
controller and first active namespace, and creates one I/O queue pair.
Commands use kernel-owned, physically contiguous DMA pages. The driver
supports read, write and flush through the common block interface used by AFS.

The block layer selects VirtIO first when available, then NVMe. It currently
selects one device and one namespace. AFS can use a raw image or a validated
[GPT partition](GPT.md). The firmware boot image is still loaded separately through the
BIOS or UEFI boot path.

## Supported configuration

- 512-byte and 4096-byte logical blocks without metadata or protection
  information. A 4 KiB namespace requires aligned requests.
- Transfers up to 32 512-byte sectors (16 KiB) per command. Multi-page DMA
  uses PRP2 and a bounded PRP list, matching the AFS four-block read batch.
- One outstanding command and one I/O queue pair. Completion uses MSI-X when
  the bootstrap APIC is available; otherwise the bootstrap timer polls the
  completion queue. Multiple outstanding commands and queues remain open.
- A write-protected namespace can be read, but AFS writes and journal recovery
  require a writable namespace.
- Controller reset before DMA pages are released. If reset cannot be confirmed,
  the pages remain quarantined and the controller is not reused.
- Recovery is bound to the original PCI address and IDs, controller serial,
  namespace ID, capacity and logical block size. A mismatch prevents further
  access through the mounted device.

The driver assumes DMA addresses are physical addresses reachable by the
controller. IOMMU configuration, hot removal, power management, multipath,
multiple namespace selection and physical-device testing
remain open. Never attach a disk containing valuable data to a development
build. A valid AFS journal may be replayed during mounting.

## Verification

Run make nvme-qemu-test with QEMU and OVMF installed. The suite exercises
BIOS and UEFI with 512-byte and 4096-byte namespaces, 64 KiB file writes,
readback, flushes, reboot and host-side AFS validation. It also checks a
non-default namespace ID, rejects an unsupported block size, and injects
controller and journal failures to verify recovery. A separate identity-change
test verifies that recovery refuses access and preserves the existing file. Fault injection is
compiled only into test images.

The normal BIOS and UEFI runs verify MSI-X completion delivery and wakeup of a
blocked storage task. Delayed concurrent reads exercise the timer polling path;
test-only builds also disable MSI-X setup to verify the polling fallback in
both firmware paths. AFS reads use batches of up to four adjacent 4 KiB blocks;
the NVMe suite verifies that 16 KiB DMA path for both namespace LBA sizes under
BIOS and UEFI.

`make system-disk-4k-qemu-test` additionally boots the UEFI GPT desktop image
from a 4 KiB-logical-sector NVMe namespace, writes and remounts AFS, and checks
that bytes outside the AFS partition did not change. This system-disk format
currently has no BIOS boot path.

The implementation follows the queue and controller model in the
[NVM Express specifications](https://nvmexpress.org/specifications/) and is
tested with [QEMU NVMe emulation](https://www.qemu.org/docs/master/system/devices/nvme.html).
Physical NVMe controllers and real power interruption remain unverified.
