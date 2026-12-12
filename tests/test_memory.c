#include "memory.h"
#include <stdio.h>
#include <stdlib.h>

#define TEST_REGION_BASE UINT64_C(0x200000)
#define TEST_PAGE_SIZE AETHER_PAGE_SIZE
#define TEST_MANAGED_LIMIT UINT64_C(0x100000000)

struct test_bios_descriptor {
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t attributes;
};

struct test_uefi_descriptor {
    uint32_t type;
    uint32_t padding;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t number_of_pages;
    uint64_t attributes;
};

_Static_assert(sizeof(struct test_uefi_descriptor) == 40,
               "test UEFI descriptor layout");

static void require(bool condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "memory test failed: %s\n", message);
        exit(1);
    }
}

static struct aether_boot_info make_boot_info(uint32_t firmware,
                                               const void *map,
                                               uint64_t map_size,
                                               uint64_t descriptor_size) {
    return (struct aether_boot_info) {
        .magic = AETHER_BOOT_INFO_MAGIC,
        .version = AETHER_BOOT_INFO_VERSION,
        .size = sizeof(struct aether_boot_info),
        .firmware_type = firmware,
        .memory_descriptor_version = 1,
        .memory_map_address = (uintptr_t)map,
        .memory_map_size = map_size,
        .memory_descriptor_size = descriptor_size,
        .kernel_address = 0,
        .kernel_memory_size = 0,
    };
}

static void test_bios_reserved_overlap(void) {
    const struct test_bios_descriptor map[] = {
        {TEST_REGION_BASE, 16u * TEST_PAGE_SIZE, 1u, 1u},
        {TEST_REGION_BASE + 4u * TEST_PAGE_SIZE, 2u * TEST_PAGE_SIZE, 2u, 1u},
    };
    struct aether_boot_info info = make_boot_info(
        AETHER_FIRMWARE_BIOS, map, sizeof(map), sizeof(map[0]));
    struct aether_memory_stats stats;
    require(aether_memory_init(&info, &stats), "valid BIOS map accepted");
    require(stats.normalized_regions == 2u, "BIOS regions normalized");
    require(stats.managed_pages == 16u, "usable BIOS pages counted");
    require(stats.free_pages == 14u, "reserved overlap removed from free pages");
    require(!aether_page_free(TEST_MANAGED_LIMIT), "out-of-range free rejected");

    for (uint32_t page = 0; page < 4u; ++page)
        require(aether_page_alloc() == TEST_REGION_BASE + page * TEST_PAGE_SIZE,
                "allocate usable pages before reserved overlap");
    require(aether_page_alloc() == TEST_REGION_BASE + 6u * TEST_PAGE_SIZE,
            "reserved BIOS overlap is not allocated");
}

static void test_uefi_reserved_overlap(void) {
    const struct test_uefi_descriptor map[] = {
        {7u, 0u, TEST_REGION_BASE, 0u, 16u, 0u},
        {9u, 0u, TEST_REGION_BASE + 8u * TEST_PAGE_SIZE,
         0u, 2u, 0u},
    };
    struct aether_boot_info info = make_boot_info(
        AETHER_FIRMWARE_UEFI, map, sizeof(map), sizeof(map[0]));
    struct aether_memory_stats stats;
    require(aether_memory_init(&info, &stats), "valid UEFI map accepted");
    require(stats.normalized_regions == 2u, "UEFI regions normalized");
    require(stats.managed_pages == 16u, "usable UEFI pages counted");
    require(stats.free_pages == 14u, "reserved UEFI overlap removed from free pages");
    require(!aether_page_free(TEST_MANAGED_LIMIT), "out-of-range free rejected");
    for (uint32_t page = 0; page < 8u; ++page)
        require(aether_page_alloc() == TEST_REGION_BASE + page * TEST_PAGE_SIZE,
                "allocate UEFI usable pages before overlap");
    require(aether_page_alloc() == TEST_REGION_BASE + 10u * TEST_PAGE_SIZE,
            "reserved UEFI overlap is not allocated");
}

static void test_uefi_framebuffer_reserved(void) {
    const struct test_uefi_descriptor map = {
        7u, 0u, TEST_REGION_BASE, 0u, 16u, 0u,
    };
    struct aether_boot_info info = make_boot_info(
        AETHER_FIRMWARE_UEFI, &map, sizeof(map), sizeof(map));
    info.framebuffer_address = TEST_REGION_BASE + 4u * TEST_PAGE_SIZE;
    info.framebuffer_size = 2u * TEST_PAGE_SIZE;
    struct aether_memory_stats stats;
    require(aether_memory_init(&info, &stats), "UEFI map with framebuffer accepted");
    require(stats.managed_pages == 16u && stats.free_pages == 14u,
            "framebuffer pages are withheld from the allocator");
    for (uint32_t page = 0; page < 4u; ++page)
        require(aether_page_alloc() == TEST_REGION_BASE + page * TEST_PAGE_SIZE,
                "allocate usable UEFI pages before framebuffer");
    require(aether_page_alloc() == TEST_REGION_BASE + 6u * TEST_PAGE_SIZE,
            "framebuffer pages are not allocated");
}

static void test_memory_above_1g(void) {
    const uint64_t high_base = UINT64_C(0x40000000);
    const struct test_bios_descriptor map = {
        high_base, 4u * TEST_PAGE_SIZE, 1u, 1u,
    };
    struct aether_boot_info info = make_boot_info(
        AETHER_FIRMWARE_BIOS, &map, sizeof(map), sizeof(map));
    struct aether_memory_stats stats;
    require(aether_memory_init(&info, &stats), "valid high-memory BIOS map accepted");
    require(stats.free_pages_above_1g == 4u,
            "free pages above 1 GiB are counted");
    require(aether_page_alloc_from(high_base) == high_base,
            "allocator returns a physical page above 1 GiB");
    require(aether_page_free(high_base), "high physical page can be freed");
    require(!aether_page_alloc_from(TEST_MANAGED_LIMIT),
            "allocation at exclusive physical limit rejected");
}

static void test_incomplete_and_malformed_bios_maps(void) {
    const struct test_bios_descriptor map = {
        TEST_REGION_BASE, 8u * TEST_PAGE_SIZE, 1u, 1u,
    };
    struct aether_boot_info info = make_boot_info(
        AETHER_FIRMWARE_BIOS, &map, sizeof(map), sizeof(map));
    info.memory_descriptor_version |= 0x80000000u;
    require(!aether_memory_init(&info, NULL), "truncated BIOS map rejected");
    require(aether_page_alloc() == 0, "allocator disabled after truncated map");

    info.memory_descriptor_version = 1u;
    info.memory_map_size = sizeof(map) + 1u;
    require(!aether_memory_init(&info, NULL), "partial BIOS descriptor rejected");
    require(aether_page_alloc() == 0, "allocator disabled after malformed map");
}

static void test_overflowing_ranges_rejected(void) {
    const struct test_bios_descriptor bios_map = {
        UINT64_MAX - 0x7ffu, 0x2000u, 1u, 1u,
    };
    struct aether_boot_info bios = make_boot_info(
        AETHER_FIRMWARE_BIOS, &bios_map, sizeof(bios_map), sizeof(bios_map));
    require(!aether_memory_init(&bios, NULL), "overflowing E820 range rejected");

    const struct test_uefi_descriptor uefi_map = {
        7u, 0u, TEST_REGION_BASE, 0u,
        UINT64_MAX / TEST_PAGE_SIZE + 1u, 0u,
    };
    struct aether_boot_info uefi = make_boot_info(
        AETHER_FIRMWARE_UEFI, &uefi_map, sizeof(uefi_map), sizeof(uefi_map));
    require(!aether_memory_init(&uefi, NULL), "overflowing UEFI page count rejected");
}

int main(void) {
    test_bios_reserved_overlap();
    test_uefi_reserved_overlap();
    test_uefi_framebuffer_reserved();
    test_memory_above_1g();
    test_incomplete_and_malformed_bios_maps();
    test_overflowing_ranges_rejected();
    puts("memory-map normalization tests passed");
    return 0;
}
