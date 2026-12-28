# VirtIO PCI transport

AETHER supports the legacy I/O-port interface and the modern PCI capability
interface for VirtIO block and network devices. Transitional devices use the
modern interface when the capabilities are present. The legacy path remains
available for devices without modern capabilities.

The implementation follows the [OASIS VirtIO 1.2 specification](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html),
particularly sections 4.1, 5.1 and 5.2.

## Initialization

The PCI capability list is bounded and checked for cycles. Memory BARs are
sized with decoding disabled and their original values are restored. The
transport validates capability offsets, lengths and alignment against the
BAR aperture. It negotiates VERSION_1 and the device features used by each
driver, checks FEATURES_OK, configures split virtqueues and sets DRIVER_OK.
Configuration reads use the generation field to avoid torn values.

Device registers below 4 GiB use the kernel identity map with cache
disabling and NX. Higher physical BARs use a bounded shared supervisor-only
virtual arena, with the same memory attributes. The kernel checks the CPU
physical-address width before mapping. These mappings remain for the boot.
The physical page allocator still manages RAM below 4 GiB.

## Devices and limits

Block uses one queue and transfers up to 32 512-byte sectors per request in
one contiguous DMA data descriptor. AFS reads and writes its 4 KiB blocks in a single request. The driver can
leave one read-ahead request outstanding and retain its result in a
kernel-owned cache. AFS requests the next block within a file's extent.
Writes and flushes invalidate the cache after completing any outstanding
request. A failed speculative read is discarded, so a later foreground read
can issue its own request. A timeout or malformed completion still stops the
device. AFS caches its directory and inode table at mount, so ordinary
metadata lookups and write staging do not issue device requests. Mount,
recovery and kernel-only data requests still wait while holding the kernel
lock. Read-only and FLUSH features are negotiated.
AFS writes require FLUSH. Network uses one RX/TX
queue pair and negotiates the MAC address. The modern 12-byte network header
and legacy 10-byte header are handled separately. Modern network devices can
use one MSI-X entry for RX notifications, delivered to the bootstrap xAPIC.
The driver validates the PCI table aperture, masks the function during setup,
and verifies the queue-vector assignment. A failed assignment resets the
device and retries without MSI-X. Devices without MSI-X and legacy devices
use a timed polling fallback for network RX. Modern block devices also use
MSI-X for queue completions when available. The interrupt handler collects completed read-ahead data and wakes blocked
readers. Without MSI-X, the bootstrap timer polls for completion.

The network wait syscall blocks a task until an RX notification, IPC, or
its deadline. It checks the used ring while holding the kernel lock before
blocking, so a packet already in the queue is immediately visible. The IRQ
handler wakes waiters and acknowledges the local APIC. Network TX and
kernel-only block requests still poll for completion.
Ring-3 reads block only their calling task while a data block is in flight.
Ring-3 data writes, journal publication and their flushes use the owned asynchronous slot.
AFS serializes transactions and blocks competing filesystem operations until
publication or cancellation. The driver has one owned slot for reads, writes
and flushes. Mergeable buffers, offloads, multiple queue pairs and legacy INTx
routing remain open.

On a timeout or an invalid completion the drivers
reset the device before reclaiming queue memory. If reset is not acknowledged,
the device and its DMA buffers remain quarantined for the rest of the boot.
Block requests use a permanent kernel buffer, so a failed request cannot
leave the device pointing at a caller's stack.

Network syscalls attempt one reinitialization after a successfully stopped
device. The failed packet is not retransmitted. Failed storage writes are
never automatically retried because they may already have reached the disk.
An explicit AFS mount reinitializes the block device when necessary and
revalidates the volume and journal before accepting further writes.

Physical-device validation and interrupt remapping remain open. MSI-X
delivery currently assumes direct xAPIC message addressing.

## Verification

`make virtio-pci-qemu-test` boots BIOS and UEFI guests with legacy,
transitional and modern-only block devices. Each run writes an AFS file,
validates the image on the host and checks the file after reboot.
Set `AETHER_REQUIRE_HIGH_MMIO=1` to require that at least one tested device
uses a BAR above 4 GiB.

`scripts/test-virtio-net.py --interface modern --http --firmware both`
checks network TX/RX and an IPv6 HTTP exchange against the independent
socket peer in BIOS and UEFI. The `legacy` and `transitional` interface
options exercise the other paths. The default is `legacy`. The test uses
disposable images and a local socket backend.

`make virtio-recovery-qemu-test` injects an unobserved completion after
submission, then checks reset and reinitialization for block and network
devices in BIOS and UEFI across all three interfaces. It verifies subsequent
disk writes on the host and successful network transmission. The injection
also simulates a reset refusal and checks that queue addresses are retained
and reinitialization is denied. These test-only injections exercise driver
decisions on QEMU. They do not reproduce a physical device that refuses to
reset or a power interruption.

`make virtio-msix-qemu-test` boots BIOS and UEFI with one and four CPUs.
It blocks a ring-3 task, injects an Ethernet frame from a local socket, and
requires both an observed MSI-X interrupt and receipt of the frame for
modern and transitional devices. It also checks modern devices with MSI-X
disabled, legacy polling, interrupt delivery after a driver reset, and
fallback after an injected vector-assignment rejection.

`make virtio-prefetch-qemu-test` checks read-ahead, cache reuse and file
replacement under BIOS and UEFI with modern, transitional, legacy and
MSI-X-disabled block devices. The modern cases require an observed block
MSI-X completion. A separate test build simulates rejection of the MSI-X
assignment and verifies the polling fallback. It also injects a failed
speculative read and checks that foreground reads continue. The test uses
disposable AFS images and verifies the written file bytes on the host.

`make storage-wait-qemu-test` checks normal and delayed completions with BIOS and UEFI, one and four CPUs, and modern, MSI-X-disabled and legacy devices. The delayed test build holds observation for 25 timer ticks. It verifies another task runs while the reader is blocked, concurrent readers complete, a write waits for an owned read, and terminating a reader leaves storage usable. The normal modern cases require a task wake from an actual MSI-X interrupt.

The error test build injects one failed asynchronous read and verifies that the caller receives an I/O error and a subsequent read succeeds. It runs with BIOS and UEFI, with and without MSI-X.

`make storage-writes-qemu-test` exercises task-local data writes, serialized competing operations, cancellation before publication, error recovery and host-side image validation. The journal phase tests additionally cover uncertain completion and detached publication.
