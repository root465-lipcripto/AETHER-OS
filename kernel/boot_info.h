#ifndef AETHER_BOOT_INFO_H
#define AETHER_BOOT_INFO_H

#include <stdint.h>

#define AETHER_BOOT_INFO_MAGIC UINT64_C(0x4145544845524249)
#define AETHER_BOOT_INFO_VERSION 1u
#define AETHER_FIRMWARE_BIOS 1u
#define AETHER_FIRMWARE_UEFI 2u

struct aether_boot_info {
    uint64_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t firmware_type;
    uint32_t memory_descriptor_version;
    uint64_t memory_map_address;
    uint64_t memory_map_size;
    uint64_t memory_descriptor_size;
    uint64_t kernel_address;
    uint64_t kernel_file_size;
    uint64_t kernel_memory_size;
};

#endif
