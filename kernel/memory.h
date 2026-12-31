#ifndef AETHER_MEMORY_H
#define AETHER_MEMORY_H

#include <stdbool.h>
#include <stdint.h>
#include "boot_info.h"

#define AETHER_PAGE_SIZE UINT64_C(4096)
#define AETHER_MEMORY_MAP_VERSION 1u
#define AETHER_MEMORY_REGION_USABLE 1u
#define AETHER_MEMORY_REGION_RESERVED 2u

struct aether_memory_stats {
    uint32_t managed_pages;
    uint32_t free_pages;
    uint32_t free_pages_above_1g;
    uint32_t normalized_regions;
};

bool aether_memory_init(const struct aether_boot_info *boot_info,
                        struct aether_memory_stats *stats);
bool aether_memory_snapshot(struct aether_memory_stats *stats);
/* Locate two firmware-owned or BIOS-usable low pages for AP startup.
   The allocator permanently reserves the first 2 MiB. Zero means unavailable. */
uint64_t aether_memory_ap_startup_address(const struct aether_boot_info *info);
bool aether_memory_selftest(void);
void aether_memory_enable_zeroing(void);
bool aether_memory_zeroing_selftest(void);
uint64_t aether_page_alloc(void);
uint64_t aether_page_alloc_from(uint64_t minimum_address);
uint64_t aether_page_alloc_contiguous(uint32_t page_count);
bool aether_page_free(uint64_t physical_address);

#endif
