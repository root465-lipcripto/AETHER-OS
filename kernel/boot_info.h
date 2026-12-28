#ifndef AETHER_BOOT_INFO_H
#define AETHER_BOOT_INFO_H

#include <stdint.h>

#define AETHER_BOOT_INFO_MAGIC UINT64_C(0x4145544845524249)
#define AETHER_BOOT_INFO_VERSION 7u
#define AETHER_BOOT_HAS_ESP 1u
#define AETHER_BOOT_HAS_DISK 2u
#define AETHER_BOOT_HAS_VBE 4u
#define AETHER_BOOT_TRIAL_ACTIVE 1u
#define AETHER_FIRMWARE_BIOS 1u
#define AETHER_FIRMWARE_UEFI 2u

#define AETHER_FRAMEBUFFER_PIXEL_RGBX8 1u
#define AETHER_FRAMEBUFFER_PIXEL_BGRX8 2u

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
    uint64_t framebuffer_address;
    uint64_t framebuffer_size;
    uint32_t framebuffer_width;
    uint32_t framebuffer_height;
    uint32_t framebuffer_pixels_per_scanline;
    uint32_t framebuffer_pixel_format;
    uint64_t acpi_rsdp_address;
    /* Two reserved low pages for application processor startup, or zero. */
    uint64_t ap_startup_address;
    /* Firmware handoff flags and optional GPT identities. */
    uint64_t boot_device_flags;
    uint8_t boot_esp_guid[16];
    uint8_t boot_disk_guid[16];
    /* Physical UEFI Runtime Services table; SetVirtualAddressMap is not used. */
    uint64_t efi_runtime_services;
    /* Signed trial identity after the loader durably decremented its attempt. */
    uint64_t boot_trial_generation;
    uint64_t boot_trial_sequence;
    uint32_t boot_trial_slot;
    uint32_t boot_trial_flags;
};

#endif
