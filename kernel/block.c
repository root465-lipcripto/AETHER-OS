#include "block.h"
#include "gpt.h"
#include "pci.h"
#include "nvme.h"
#include "virtio_blk.h"

enum backend { NONE, VIRTIO, NVME };
static enum backend selected;
static struct aether_volume volume;
static uint64_t physical_sectors;
static bool layout_valid;
static bool probe_rejected;
static bool require_boot_esp;
static bool require_boot_disk;
static uint8_t boot_esp[16], boot_disk[16];

void aether_block_set_boot_esp(const uint8_t guid[16]) {
    if (selected != NONE || !guid) return;
    for (unsigned i=0; i<16; ++i) boot_esp[i]=guid[i];
    require_boot_esp=true;
}
void aether_block_set_boot_disk(const uint8_t guid[16]) {
    if (selected != NONE || !guid) return;
    for (unsigned i=0; i<16; ++i) boot_disk[i]=guid[i];
    require_boot_disk=true;
}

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
        !aether_gpt_select(raw_read, 0, count, logical, require_boot_esp ? boot_esp : 0,
                           require_boot_disk ? boot_disk : 0, &candidate) ||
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
    if (require_boot_esp || require_boot_disk) {
        /* Only reads are permitted while probing. Reset rejected devices
           before trying the next PCI function. Cloned ESP GUIDs are
           ambiguous, so inspect every supported controller before binding. */
        unsigned matches = 0, matching_kind = NONE;
        uint32_t matching_index = 0;
        for (unsigned kind = VIRTIO; kind <= NVME; ++kind) {
            uint32_t cursor = 0;
            while (cursor < aether_pci_count()) {
                uint32_t previous = cursor;
                bool ready = kind == VIRTIO ? aether_virtio_blk_init_next(&cursor) :
                                              aether_nvme_init_next(&cursor);
                if (!ready) {
                    if (cursor <= previous) break;
                    continue;
                }
                selected = (enum backend)kind;
                if (select_volume(false)) {
                    ++matches;
                    matching_kind = kind;
                    matching_index = cursor - 1u;
                } else probe_rejected = true;
                bool stopped = kind == VIRTIO ? aether_virtio_blk_discard_probe() :
                                               aether_nvme_discard_probe();
                selected = NONE;
                if (!stopped) return false;
            }
        }
        if (matches != 1) { probe_rejected = true; layout_valid = false; return false; }
        uint32_t cursor = matching_index;
        bool ready = matching_kind == VIRTIO ? aether_virtio_blk_init_next(&cursor) :
                                               aether_nvme_init_next(&cursor);
        if (!ready || cursor != matching_index + 1u) return false;
        selected = (enum backend)matching_kind;
        return select_volume(false);
    }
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
bool aether_block_layout_rejected(void) {
    return probe_rejected || (selected != NONE && !layout_valid);
}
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
