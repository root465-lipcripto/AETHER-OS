#ifndef AETHER_VIRTIO_BLK_H
#define AETHER_VIRTIO_BLK_H

#include <stdbool.h>
#include <stdint.h>

bool aether_virtio_blk_init(void);
/* Restart after a failed request. Remount the filesystem before further writes. */
bool aether_virtio_blk_recover(void);
bool aether_virtio_blk_modern(void);
bool aether_virtio_blk_high_mmio(void);
uint64_t aether_virtio_blk_sector_count(void);
bool aether_virtio_blk_read_sector(uint64_t sector, void *buffer);
bool aether_virtio_blk_write_sector(uint64_t sector, const void *buffer);
bool aether_virtio_blk_flush_supported(void);
bool aether_virtio_blk_flush(void);
bool aether_virtio_blk_test(void);
#if AETHER_TEST_VIRTIO_BLK == 2
bool aether_virtio_blk_recovery_test(void);
#endif

#endif
