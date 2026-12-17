#ifndef AETHER_VIRTIO_BLK_H
#define AETHER_VIRTIO_BLK_H

#include <stdbool.h>
#include <stdint.h>

bool aether_virtio_blk_init(void);
bool aether_virtio_blk_modern(void);
bool aether_virtio_blk_high_mmio(void);
uint64_t aether_virtio_blk_sector_count(void);
bool aether_virtio_blk_read_sector(uint64_t sector, void *buffer);
bool aether_virtio_blk_write_sector(uint64_t sector, const void *buffer);
bool aether_virtio_blk_flush_supported(void);
bool aether_virtio_blk_flush(void);
bool aether_virtio_blk_test(void);

#endif
