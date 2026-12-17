#ifndef AETHER_VIRTIO_BLK_H
#define AETHER_VIRTIO_BLK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool aether_virtio_blk_init(void);
bool aether_virtio_blk_init_next(uint32_t *cursor);
bool aether_virtio_blk_discard_probe(void);
/* Restart after a failed request. Remount the filesystem before further writes. */
bool aether_virtio_blk_recover(void);
bool aether_virtio_blk_modern(void);
bool aether_virtio_blk_high_mmio(void);
uint64_t aether_virtio_blk_sector_count(void);
bool aether_virtio_blk_read_sector(uint64_t sector, void *buffer);
bool aether_virtio_blk_write_sector(uint64_t sector, const void *buffer);
/* Transfers are bounded to eight 512-byte sectors. The driver owns DMA memory. */
bool aether_virtio_blk_read_sectors(uint64_t sector, void *buffer, size_t count);
bool aether_virtio_blk_write_sectors(uint64_t sector, const void *buffer, size_t count);
bool aether_virtio_blk_prefetch(uint64_t sector, size_t count);
bool aether_virtio_blk_handle_irq(void);
/* One owned asynchronous read. Start returns 1 for submitted, 0 for busy,
   or -1 for a device error. Take returns 1 for success, 0 for pending, -1
   for failure. All calls require the kernel lock. */
int aether_virtio_blk_async_start(uint64_t owner, uint64_t sector, size_t count);
int aether_virtio_blk_async_take(uint64_t owner, size_t offset, void *out, size_t length);
int aether_virtio_blk_async_write(uint64_t owner, uint64_t sector,
                                  const void *data, size_t count);
int aether_virtio_blk_async_flush(uint64_t owner);
int aether_virtio_blk_async_finish(uint64_t owner);
/* Transfer an outstanding request to a kernel recovery owner under the lock. */
bool aether_virtio_blk_async_reassign(uint64_t owner, uint64_t new_owner);
#if AETHER_TEST_JOURNAL_HOLD != 0
void aether_virtio_blk_test_hold(unsigned ticks);
#endif
bool aether_virtio_blk_async_available(uint64_t owner);
void aether_virtio_blk_async_cancel(uint64_t owner);
void aether_virtio_blk_poll(void);
bool aether_virtio_blk_flush_supported(void);
bool aether_virtio_blk_flush(void);
bool aether_virtio_blk_test(void);
#if AETHER_TEST_VIRTIO_BLK == 2
bool aether_virtio_blk_recovery_test(void);
#endif

#endif
