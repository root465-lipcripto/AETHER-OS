#include "block.h"
#include "nvme.h"
#include "virtio_blk.h"

enum backend { NONE, VIRTIO, NVME };
static enum backend selected;

bool aether_block_init(void) {
    if (selected == VIRTIO) return aether_virtio_blk_sector_count() != 0;
    if (selected == NVME) return aether_nvme_sector_count() != 0;
    if (aether_virtio_blk_init()) { selected = VIRTIO; return true; }
    if (aether_nvme_init()) { selected = NVME; return true; }
    return false;
}
bool aether_block_recover(void) {
    if (selected == VIRTIO) return aether_virtio_blk_recover();
    if (selected == NVME) return aether_nvme_recover();
    return false;
}
const char *aether_block_name(void) {
    return selected == VIRTIO ? "VirtIO" : selected == NVME ? "NVMe" : "none";
}
uint64_t aether_block_sector_count(void) {
    return selected == VIRTIO ? aether_virtio_blk_sector_count() :
           selected == NVME ? aether_nvme_sector_count() : 0;
}
bool aether_block_flush_supported(void) {
    return selected == VIRTIO ? aether_virtio_blk_flush_supported() :
           selected == NVME && aether_nvme_flush_supported();
}
bool aether_block_read_sectors(uint64_t s, void *p, size_t n) {
    return selected == VIRTIO ? aether_virtio_blk_read_sectors(s, p, n) :
           selected == NVME && aether_nvme_read_sectors(s, p, n);
}
bool aether_block_write_sectors(uint64_t s, const void *p, size_t n) {
    return selected == VIRTIO ? aether_virtio_blk_write_sectors(s, p, n) :
           selected == NVME && aether_nvme_write_sectors(s, p, n);
}
bool aether_block_flush(void) {
    return selected == VIRTIO ? aether_virtio_blk_flush() :
           selected == NVME && aether_nvme_flush();
}
bool aether_block_prefetch(uint64_t s, size_t n) {
    return selected == VIRTIO && aether_virtio_blk_prefetch(s, n);
}
int aether_block_async_start(uint64_t o, uint64_t s, size_t n) {
    return selected == VIRTIO ? aether_virtio_blk_async_start(o, s, n) :
           selected == NVME ? aether_nvme_async_start(o, s, n) : -1;
}
int aether_block_async_write(uint64_t o, uint64_t s, const void *p, size_t n) {
    return selected == VIRTIO ? aether_virtio_blk_async_write(o, s, p, n) :
           selected == NVME ? aether_nvme_async_write(o, s, p, n) : -1;
}
int aether_block_async_flush(uint64_t o) {
    return selected == VIRTIO ? aether_virtio_blk_async_flush(o) :
           selected == NVME ? aether_nvme_async_flush(o) : -1;
}
int aether_block_async_take(uint64_t o, size_t offset, void *p, size_t n) {
    return selected == VIRTIO ? aether_virtio_blk_async_take(o, offset, p, n) :
           selected == NVME ? aether_nvme_async_take(o, offset, p, n) : -1;
}
int aether_block_async_finish(uint64_t o) {
    return selected == VIRTIO ? aether_virtio_blk_async_finish(o) :
           selected == NVME ? aether_nvme_async_finish(o) : -1;
}
bool aether_block_async_available(uint64_t o) {
    return selected == VIRTIO ? aether_virtio_blk_async_available(o) :
           selected == NVME ? aether_nvme_async_available(o) : true;
}
bool aether_block_async_reassign(uint64_t o, uint64_t n) {
    return selected == VIRTIO ? aether_virtio_blk_async_reassign(o, n) :
           selected == NVME && aether_nvme_async_reassign(o, n);
}
void aether_block_async_cancel(uint64_t o) {
    if (selected == VIRTIO) aether_virtio_blk_async_cancel(o);
    else if (selected == NVME) aether_nvme_async_cancel(o);
}
void aether_block_poll(void) {
    if (selected == VIRTIO) aether_virtio_blk_poll();
    else if (selected == NVME) aether_nvme_poll();
}
