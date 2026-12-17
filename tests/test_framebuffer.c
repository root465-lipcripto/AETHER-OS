#include "framebuffer.h"
#include <stdio.h>
#include <stdlib.h>

static void require(bool condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "framebuffer test failed: %s\n", message);
        exit(1);
    }
}

static struct aether_boot_info valid_info(void) {
    return (struct aether_boot_info) {
        .magic = AETHER_BOOT_INFO_MAGIC,
        .version = AETHER_BOOT_INFO_VERSION,
        .size = sizeof(struct aether_boot_info),
        .firmware_type = AETHER_FIRMWARE_UEFI,
        .framebuffer_address = UINT64_C(0xe0000000),
        .framebuffer_size = UINT64_C(1024) * 768u * 4u,
        .framebuffer_width = 1024,
        .framebuffer_height = 768,
        .framebuffer_pixels_per_scanline = 1024,
        .framebuffer_pixel_format = AETHER_FRAMEBUFFER_PIXEL_RGBX8,
    };
}

int main(void) {
    struct aether_boot_info info = valid_info();
    require(aether_framebuffer_validate(&info), "valid RGBX GOP framebuffer accepted");

    info.framebuffer_pixel_format = AETHER_FRAMEBUFFER_PIXEL_BGRX8;
    require(aether_framebuffer_validate(&info), "valid BGRX GOP framebuffer accepted");

    info = valid_info();
    info.framebuffer_pixels_per_scanline = 2048;
    info.framebuffer_size = UINT64_C(2048) * 768u * 4u;
    require(aether_framebuffer_validate(&info), "padded scanline extent accepted");

    info = valid_info();
    info.firmware_type = AETHER_FIRMWARE_BIOS;
    require(!aether_framebuffer_validate(&info), "BIOS cannot advertise a UEFI GOP framebuffer");
    info.boot_device_flags = AETHER_BOOT_HAS_VBE;
    require(aether_framebuffer_validate(&info), "validated BIOS VBE framebuffer accepted");
    info = valid_info();
    info.framebuffer_pixel_format = 3;
    require(!aether_framebuffer_validate(&info), "unknown pixel format rejected");
    info = valid_info();
    info.framebuffer_address = 0;
    require(!aether_framebuffer_validate(&info), "null framebuffer rejected");
    info = valid_info();
    info.framebuffer_pixels_per_scanline = info.framebuffer_width - 1u;
    require(!aether_framebuffer_validate(&info), "short scanline rejected");
    info = valid_info();
    info.framebuffer_size--;
    require(!aether_framebuffer_validate(&info), "undersized framebuffer rejected");
    info = valid_info();
    info.framebuffer_address = UINT64_C(0xfffff000);
    info.framebuffer_size = 4096;
    info.framebuffer_width = 1;
    info.framebuffer_height = 1;
    info.framebuffer_pixels_per_scanline = 1;
    require(aether_framebuffer_validate(&info), "last mapped framebuffer page accepted");
    info.framebuffer_size = 8192;
    require(!aether_framebuffer_validate(&info), "framebuffer beyond direct map rejected");
    info = valid_info();
    info.framebuffer_address++;
    require(!aether_framebuffer_validate(&info), "unaligned framebuffer rejected");
    info = valid_info();
    info.framebuffer_width = 8193;
    require(!aether_framebuffer_validate(&info), "excessive framebuffer dimensions rejected");
    info = valid_info();
    info.version++;
    require(!aether_framebuffer_validate(&info), "unknown boot-info version rejected");

    puts("framebuffer handoff validation tests passed");
    return 0;
}
