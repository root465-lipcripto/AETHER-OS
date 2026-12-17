#include "block.h"
#include "gpt.h"
#include "nvme.h"
#include "virtio_blk.h"

enum backend { NONE, VIRTIO, NVME };
static enum backend selected;
static struct aether_volume volume;
static uint64_t physical_sectors;
static bool layout_valid;

static uint64_t raw_count(void) {
    return selected == VIRTIO ? aether_virtio_blk_sector_count() :
           selected == NVME ? aether_nvme_sector_count() : 0;
}
static bool raw_read(void *context, uint64_t s, void *p, size_t n) {
    (void)context;
    return selected == VIRTIO ? aether_virtio_blk_read_sectors(s, p, n) :
           selected == NVME && aether_nvme_read_sectors(s, p, n);
}
static bool select_volume(bool recovering) {
    struct aether_volume candidate;
    uint64_t count = raw_count();
    uint32_t logical = selected == NVME ? aether_nvme_lba_size() : 512u;
    layout_valid = false;
    if (!count || (recovering && count != physical_sectors) ||
        !aether_gpt_select(raw_read, 0, count, logical, &candidate) ||
        (recovering && !aether_gpt_same(&volume, &candidate))) return false;
    volume = candidate;
    physical_sectors = count;
    layout_valid = true;
    return true;
}
static bool translate(uint64_t *sector, size_t count) {
    if (!layout_valid || raw_count() != physical_sectors || !count ||
        *sector >= volume.sectors || count > volume.sectors - *sector) return false;
    *sector += volume.start;
    return true;
}

bool aether_block_init(void) {
    if (selected != NONE) return layout_valid && raw_count() == physical_sectors;
    if (aether_virtio_blk_init()) selected = VIRTIO;
    else if (aether_nvme_init()) selected = NVME;
    else return false;
    return select_volume(false);
}
bool aether_block_recover(void) {
    if (!raw_count()) {
        bool recovered = selected == VIRTIO ? aether_virtio_blk_recover() :
                         selected == NVME && aether_nvme_recover();
        if (!recovered) { layout_valid = false; return false; }
    }
    return select_volume(true);
}
const char *aether_block_name(void) {
    return selected == VIRTIO ? "VirtIO" : selected == NVME ? "NVMe" : "none";
}
bool aether_block_layout_rejected(void) { return selected != NONE && !layout_valid; }
uint64_t aether_block_sector_count(void) {
    return layout_valid && raw_count() == physical_sectors ? volume.sectors : 0;
}
bool aether_block_flush_supported(void) {
    if (!aether_block_sector_count()) return false;
    return selected == VIRTIO ? aether_virtio_blk_flush_supported() :
           selected == NVME && aether_nvme_flush_supported();
}
bool aether_block_read_sectors(uint64_t s, void *p, size_t n) {
    if (!translate(&s, n)) return false;
    return selected == VIRTIO ? aether_virtio_blk_read_sectors(s, p, n) :
           selected == NVME && aether_nvme_read_sectors(s, p, n);
}
bool aether_block_write_sectors(uint64_t s, const void *p, size_t n) {
    if (!translate(&s, n)) return false;
    return selected == VIRTIO ? aether_virtio_blk_write_sectors(s, p, n) :
           selected == NVME && aether_nvme_write_sectors(s, p, n);
}
bool aether_block_flush(void) {
    if (!aether_block_sector_count()) return false;
    return selected == VIRTIO ? aether_virtio_blk_flush() :
           selected == NVME && aether_nvme_flush();
}
bool aether_block_prefetch(uint64_t s, size_t n) {
    if (!translate(&s, n)) return false;
    return selected == VIRTIO && aether_virtio_blk_prefetch(s, n);
}
int aether_block_async_start(uint64_t o, uint64_t s, size_t n) {
    if (!translate(&s, n)) return -1;
    return selected == VIRTIO ? aether_virtio_blk_async_start(o, s, n) :
           selected == NVME ? aether_nvme_async_start(o, s, n) : -1;
}
int aether_block_async_write(uint64_t o, uint64_t s, const void *p, size_t n) {
    if (!translate(&s, n)) return -1;
    return selected == VIRTIO ? aether_virtio_blk_async_write(o, s, p, n) :
           selected == NVME ? aether_nvme_async_write(o, s, p, n) : -1;
}
int aether_block_async_flush(uint64_t o) {
    if (!aether_block_sector_count()) return -1;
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
