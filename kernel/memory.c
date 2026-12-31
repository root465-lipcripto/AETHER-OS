#include "memory.h"
#include <stddef.h>

#define AETHER_MANAGED_LIMIT UINT64_C(0x100000000) /* Current bootstrap map: 0..4 GiB. */
#define AETHER_HIGH_MEMORY_START UINT64_C(0x40000000)
#define AETHER_PAGE_COUNT (AETHER_MANAGED_LIMIT / AETHER_PAGE_SIZE)
#define AETHER_BITMAP_BYTES (AETHER_PAGE_COUNT / 8u)
#define AETHER_LOW_RESERVED_LIMIT UINT64_C(0x200000)
#define AETHER_MAX_MEMORY_REGIONS 512u
#define UEFI_MEMORY_CONVENTIONAL 7u
#define BIOS_E820_MEMORY_USABLE 1u
#define BIOS_E820_ATTRIBUTES_ENABLED 1u

struct uefi_memory_descriptor_v1 {
    uint32_t type;
    uint32_t padding;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t number_of_pages;
    uint64_t attributes;
};

_Static_assert(sizeof(struct uefi_memory_descriptor_v1) == 40,
               "UEFI x64 memory descriptor prefix");

struct bios_e820_descriptor_v1 {
    uint64_t physical_start;
    uint64_t length;
    uint32_t type;
    uint32_t attributes;
};

_Static_assert(sizeof(struct bios_e820_descriptor_v1) == 24,
               "BIOS E820 descriptor layout");

struct aether_memory_region {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
};

_Static_assert(sizeof(struct aether_memory_region) == 24,
               "AETHER normalized memory region layout");

/* A set bit means unavailable. allocated_bitmap distinguishes releasable pages. */
static uint8_t used_bitmap[AETHER_BITMAP_BYTES];
static uint8_t allocated_bitmap[AETHER_BITMAP_BYTES];
static struct aether_memory_region regions[AETHER_MAX_MEMORY_REGIONS];
static uint32_t region_count;
static uint32_t normalized_map_version;
static uint32_t managed_pages;
static uint32_t free_pages;
static uint32_t free_pages_above_1g;
static bool initialized;
static bool zero_allocated_pages;

static bool bit_is_set(const uint8_t *bitmap, uint32_t index) {
    return (bitmap[index >> 3] & (uint8_t)(1u << (index & 7u))) != 0;
}

static void set_bit(uint8_t *bitmap, uint32_t index) {
    bitmap[index >> 3] |= (uint8_t)(1u << (index & 7u));
}

static void clear_bit(uint8_t *bitmap, uint32_t index) {
    bitmap[index >> 3] &= (uint8_t)~(1u << (index & 7u));
}

static void zero_page_contents(uint64_t physical_address) {
    volatile uint64_t *words = (volatile uint64_t *)(uintptr_t)physical_address;
    for (uint32_t i = 0; i < AETHER_PAGE_SIZE / sizeof(uint64_t); ++i)
        words[i] = 0;
}

static void reserve_range(uint64_t base, uint64_t length) {
    if (length == 0 || base >= AETHER_MANAGED_LIMIT || UINT64_MAX - base < length)
        return;
    uint64_t end = base + length;
    if (end > AETHER_MANAGED_LIMIT) end = AETHER_MANAGED_LIMIT;
    uint32_t first = (uint32_t)(base / AETHER_PAGE_SIZE);
    uint32_t last = (uint32_t)((end + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
    if (last > AETHER_PAGE_COUNT) last = AETHER_PAGE_COUNT;
    for (uint32_t page = first; page < last; ++page) {
        if (!bit_is_set(used_bitmap, page)) {
            set_bit(used_bitmap, page);
            if (free_pages != 0) --free_pages;
            if ((uint64_t)page * AETHER_PAGE_SIZE >= AETHER_HIGH_MEMORY_START &&
                free_pages_above_1g != 0)
                --free_pages_above_1g;
        }
    }
}

static void release_usable_bytes(uint64_t base, uint64_t length) {
    if (length == 0 || base >= AETHER_MANAGED_LIMIT || UINT64_MAX - base < length)
        return;
    uint64_t end = base + length;
    if (end > AETHER_MANAGED_LIMIT) end = AETHER_MANAGED_LIMIT;
    uint32_t first = (uint32_t)((base + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE);
    uint32_t last = (uint32_t)(end / AETHER_PAGE_SIZE);
    if (last > AETHER_PAGE_COUNT) last = AETHER_PAGE_COUNT;
    for (uint32_t page = first; page < last; ++page) {
        if (bit_is_set(used_bitmap, page)) {
            clear_bit(used_bitmap, page);
            ++free_pages;
            ++managed_pages;
            if ((uint64_t)page * AETHER_PAGE_SIZE >= AETHER_HIGH_MEMORY_START)
                ++free_pages_above_1g;
        }
    }
}

static bool append_region(uint64_t base, uint64_t length, uint32_t type) {
    if (length == 0) return true;
    if (UINT64_MAX - base < length || region_count >= AETHER_MAX_MEMORY_REGIONS)
        return false;
    regions[region_count++] = (struct aether_memory_region) {
        .base = base,
        .length = length,
        .type = type,
        .reserved = 0,
    };
    return true;
}

static bool normalize_uefi_map(const struct aether_boot_info *info,
                               const uint8_t *map) {
    if (info->memory_descriptor_size < sizeof(struct uefi_memory_descriptor_v1))
        return false;
    for (uint64_t offset = 0; offset < info->memory_map_size;
         offset += info->memory_descriptor_size) {
        const struct uefi_memory_descriptor_v1 *descriptor =
            (const struct uefi_memory_descriptor_v1 *)(const void *)(map + offset);
        if (descriptor->number_of_pages > UINT64_MAX / AETHER_PAGE_SIZE)
            return false;
        uint32_t type = descriptor->type == UEFI_MEMORY_CONVENTIONAL
            ? AETHER_MEMORY_REGION_USABLE : AETHER_MEMORY_REGION_RESERVED;
        if (!append_region(descriptor->physical_start,
                           descriptor->number_of_pages * AETHER_PAGE_SIZE, type))
            return false;
    }
    return true;
}

static bool normalize_bios_map(const struct aether_boot_info *info,
                               const uint8_t *map) {
    if ((info->memory_descriptor_version & 0x80000000u) != 0 ||
        info->memory_descriptor_size < sizeof(struct bios_e820_descriptor_v1))
        return false;
    for (uint64_t offset = 0; offset < info->memory_map_size;
         offset += info->memory_descriptor_size) {
        const struct bios_e820_descriptor_v1 *descriptor =
            (const struct bios_e820_descriptor_v1 *)(const void *)(map + offset);
        uint32_t type = descriptor->type == BIOS_E820_MEMORY_USABLE &&
                        (descriptor->attributes & BIOS_E820_ATTRIBUTES_ENABLED) != 0
            ? AETHER_MEMORY_REGION_USABLE : AETHER_MEMORY_REGION_RESERVED;
        if (!append_region(descriptor->physical_start, descriptor->length, type))
            return false;
    }
    return true;
}

bool aether_memory_init(const struct aether_boot_info *info,
                        struct aether_memory_stats *stats) {
    initialized = false;
    managed_pages = 0;
    free_pages = 0;
    free_pages_above_1g = 0;
    zero_allocated_pages = false;
    region_count = 0;
    normalized_map_version = AETHER_MEMORY_MAP_VERSION;
    for (uint32_t i = 0; i < AETHER_BITMAP_BYTES; ++i) {
        used_bitmap[i] = 0xffu;
        allocated_bitmap[i] = 0;
    }

    if (!info || info->magic != AETHER_BOOT_INFO_MAGIC ||
        info->version != AETHER_BOOT_INFO_VERSION ||
        info->size < sizeof(*info) ||
        info->memory_map_address == 0 ||
        info->memory_descriptor_size == 0 ||
        info->memory_descriptor_size > UINT32_MAX || info->memory_map_size == 0 ||
        info->memory_map_size % info->memory_descriptor_size != 0 ||
        info->memory_map_size > UINTPTR_MAX - (uintptr_t)info->memory_map_address)
        return false;

    const uint8_t *map = (const uint8_t *)(uintptr_t)info->memory_map_address;
    bool normalized = false;
    if (info->firmware_type == AETHER_FIRMWARE_UEFI)
        normalized = normalize_uefi_map(info, map);
    else if (info->firmware_type == AETHER_FIRMWARE_BIOS)
        normalized = normalize_bios_map(info, map);
    if (!normalized || region_count == 0 ||
        normalized_map_version != AETHER_MEMORY_MAP_VERSION)
        return false;

    for (uint32_t i = 0; i < region_count; ++i) {
        if (regions[i].type == AETHER_MEMORY_REGION_USABLE)
            release_usable_bytes(regions[i].base, regions[i].length);
    }
    /* A reserved firmware entry must win if firmware ranges overlap. */
    for (uint32_t i = 0; i < region_count; ++i) {
        if (regions[i].type != AETHER_MEMORY_REGION_USABLE)
            reserve_range(regions[i].base, regions[i].length);
    }

    /* GOP memory must never be handed to the general page allocator. */
    if (info->firmware_type == AETHER_FIRMWARE_UEFI &&
        info->framebuffer_address != 0 && info->framebuffer_size != 0)
        reserve_range(info->framebuffer_address, info->framebuffer_size);
    reserve_range(0, AETHER_LOW_RESERVED_LIMIT);
    reserve_range(info->kernel_address, info->kernel_memory_size);
    reserve_range((uintptr_t)info, AETHER_PAGE_SIZE);
    reserve_range(info->memory_map_address, info->memory_map_size);

    initialized = true;
    if (stats) {
        stats->managed_pages = managed_pages;
        stats->free_pages = free_pages;
        stats->free_pages_above_1g = free_pages_above_1g;
        stats->normalized_regions = region_count;
    }
    return true;
}

bool aether_memory_snapshot(struct aether_memory_stats *stats) {
    if (!initialized || !stats) return false;
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    stats->managed_pages = managed_pages;
    stats->free_pages = free_pages;
    stats->free_pages_above_1g = free_pages_above_1g;
    stats->normalized_regions = region_count;
    if (flags & (UINT64_C(1) << 9)) __asm__ volatile("sti" ::: "memory");
    return true;
}

/* The BIOS has no page allocation service after handoff. Use only a pair
   explicitly covered by usable E820 RAM and not overlapped by a reserved entry.
   UEFI reserves its pair through AllocatePages before ExitBootServices. */
uint64_t aether_memory_ap_startup_address(const struct aether_boot_info *info) {
    if (!initialized || !info || info->magic != AETHER_BOOT_INFO_MAGIC ||
        info->version != AETHER_BOOT_INFO_VERSION || info->size < sizeof(*info))
        return 0;
    if (info->firmware_type == AETHER_FIRMWARE_UEFI) {
        uint64_t address = info->ap_startup_address;
        if (address < 0x20000u || address > 0x9e000u || (address & 0xfffu))
            return 0;
        const uint8_t *map = (const uint8_t *)(uintptr_t)info->memory_map_address;
        for (uint64_t off = 0; off < info->memory_map_size; off += info->memory_descriptor_size) {
            const struct uefi_memory_descriptor_v1 *d =
                (const struct uefi_memory_descriptor_v1 *)(const void *)(map + off);
            if (d->type == 2u && d->number_of_pages <= UINT64_MAX / AETHER_PAGE_SIZE &&
                address >= d->physical_start &&
                address - d->physical_start <= d->number_of_pages * AETHER_PAGE_SIZE &&
                2u * AETHER_PAGE_SIZE <= d->number_of_pages * AETHER_PAGE_SIZE -
                    (address - d->physical_start)) return address;
        }
        return 0;
    }
    if (info->firmware_type != AETHER_FIRMWARE_BIOS) return 0;
    for (uint64_t address = 0x80000u; address <= 0x8e000u; address += AETHER_PAGE_SIZE) {
        bool usable = false, reserved = false;
        uint64_t end = address + 2u * AETHER_PAGE_SIZE;
        for (uint32_t i = 0; i < region_count; ++i) {
            const struct aether_memory_region *r = &regions[i];
            if (r->type == AETHER_MEMORY_REGION_USABLE) {
                if (address >= r->base && end - r->base <= r->length) usable = true;
            } else if (r->base < end && (r->base >= address || address - r->base < r->length))
                reserved = true;
        }
        if (usable && !reserved) return address;
    }
    return 0;
}

uint64_t aether_page_alloc(void) {
    return aether_page_alloc_from(AETHER_LOW_RESERVED_LIMIT);
}

uint64_t aether_page_alloc_from(uint64_t minimum_address) {
    if (!initialized || free_pages == 0 || minimum_address >= AETHER_MANAGED_LIMIT)
        return 0;
    uint64_t first = (minimum_address + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE;
    if (first < AETHER_LOW_RESERVED_LIMIT / AETHER_PAGE_SIZE)
        first = AETHER_LOW_RESERVED_LIMIT / AETHER_PAGE_SIZE;
    const uint32_t first_page = (uint32_t)first;
    for (uint32_t page = first_page; page < AETHER_PAGE_COUNT; ++page) {
        if (!bit_is_set(used_bitmap, page)) {
            set_bit(used_bitmap, page);
            set_bit(allocated_bitmap, page);
            --free_pages;
            if ((uint64_t)page * AETHER_PAGE_SIZE >= AETHER_HIGH_MEMORY_START)
                --free_pages_above_1g;
            uint64_t physical_address = (uint64_t)page * AETHER_PAGE_SIZE;
            if (zero_allocated_pages) zero_page_contents(physical_address);
            return physical_address;
        }
    }
    return 0;
}

uint64_t aether_page_alloc_contiguous(uint32_t page_count) {
    if (!initialized || page_count == 0 || page_count > AETHER_PAGE_COUNT ||
        free_pages < page_count) return 0;
    uint32_t run = 0;
    uint32_t start = (uint32_t)(AETHER_LOW_RESERVED_LIMIT / AETHER_PAGE_SIZE);
    for (uint32_t page = start; page < AETHER_PAGE_COUNT; ++page) {
        if (bit_is_set(used_bitmap, page)) run = 0;
        else if (++run == page_count) {
            uint32_t first = page + 1u - page_count;
            for (uint32_t allocated = first; allocated <= page; ++allocated) {
                set_bit(used_bitmap, allocated);
                set_bit(allocated_bitmap, allocated);
                --free_pages;
                if ((uint64_t)allocated * AETHER_PAGE_SIZE >= AETHER_HIGH_MEMORY_START)
                    --free_pages_above_1g;
                if (zero_allocated_pages)
                    zero_page_contents((uint64_t)allocated * AETHER_PAGE_SIZE);
            }
            return (uint64_t)first * AETHER_PAGE_SIZE;
        }
    }
    return 0;
}

void aether_memory_enable_zeroing(void) {
    zero_allocated_pages = initialized;
}

static bool verify_zero_on_reuse(uint64_t minimum_address) {
    uint64_t original = aether_page_alloc_from(minimum_address);
    if (original == 0) return false;
    volatile uint64_t *words = (volatile uint64_t *)(uintptr_t)original;
    for (uint32_t i = 0; i < AETHER_PAGE_SIZE / sizeof(uint64_t); ++i)
        words[i] = UINT64_C(0xa37e5afe55aa0011);
    if (!aether_page_free(original)) return false;
    uint64_t recycled = aether_page_alloc_from(minimum_address);
    if (recycled != original) {
        if (recycled != 0) (void)aether_page_free(recycled);
        return false;
    }
    bool cleared = true;
    for (uint32_t i = 0; i < AETHER_PAGE_SIZE / sizeof(uint64_t); ++i) {
        if (words[i] != 0) cleared = false;
    }
    return aether_page_free(recycled) && cleared;
}

bool aether_memory_zeroing_selftest(void) {
    if (!initialized || !zero_allocated_pages ||
        !verify_zero_on_reuse(AETHER_LOW_RESERVED_LIMIT))
        return false;
    if (free_pages_above_1g != 0 &&
        !verify_zero_on_reuse(AETHER_HIGH_MEMORY_START))
        return false;
    return true;
}

bool aether_memory_selftest(void) {
    uint32_t free_before = free_pages;
    uint64_t pages[16];
    bool valid = !aether_page_free(0) && !aether_page_free(1) &&
                 !aether_page_free(AETHER_PAGE_SIZE) &&
                 !aether_page_free(AETHER_HIGH_MEMORY_START) &&
                 !aether_page_free(AETHER_MANAGED_LIMIT);
    for (uint32_t round = 0; round < 32 && valid; ++round) {
        uint32_t allocated = 0;
        for (; allocated < 16;) {
            uint64_t page = aether_page_alloc();
            if (page == 0) {
                valid = false;
                break;
            }
            pages[allocated++] = page;
            if (page < AETHER_LOW_RESERVED_LIMIT ||
                page % AETHER_PAGE_SIZE != 0) {
                valid = false;
            }
            for (uint32_t previous = 0; previous + 1u < allocated; ++previous) {
                if (pages[previous] == page) valid = false;
            }
            if (!valid) break;
        }
        while (allocated != 0) {
            --allocated;
            if (!aether_page_free(pages[allocated])) valid = false;
        }
        if (free_pages != free_before) valid = false;
    }
    if (valid && free_pages_above_1g != 0) {
        uint64_t high_page = aether_page_alloc_from(AETHER_HIGH_MEMORY_START);
        valid = high_page >= AETHER_HIGH_MEMORY_START &&
                high_page < AETHER_MANAGED_LIMIT &&
                aether_page_free(high_page) && valid;
    }
    return valid && free_pages == free_before;
}

bool aether_page_free(uint64_t physical_address) {
    if (!initialized || physical_address % AETHER_PAGE_SIZE != 0 ||
        physical_address >= AETHER_MANAGED_LIMIT)
        return false;
    uint32_t page = (uint32_t)(physical_address / AETHER_PAGE_SIZE);
    if (!bit_is_set(allocated_bitmap, page)) return false;
    clear_bit(allocated_bitmap, page);
    clear_bit(used_bitmap, page);
    ++free_pages;
    if (physical_address >= AETHER_HIGH_MEMORY_START)
        ++free_pages_above_1g;
    return true;
}
