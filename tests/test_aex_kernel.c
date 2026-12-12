#include "aex.h"
#include <stdio.h>
#include <string.h>

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *p, uint32_t value) {
    for (uint32_t i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8u * i));
}

static uint32_t image_crc(const uint8_t *bytes, uint32_t size) {
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 0; i < size; ++i) {
        uint8_t byte = (i >= 40u && i < 44u) ? 0 : bytes[i];
        crc ^= byte;
        for (uint32_t bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return ~crc;
}

static void reseal(uint8_t *bytes, uint32_t size) {
    put32(bytes + 40, image_crc(bytes, size));
}

int main(void) {
    uint8_t image[96] = {0};
    struct aether_aex_image parsed;
    memcpy(image, "AEX1", 4);
    put16(image + 4, 1);
    put16(image + 6, AETHER_AEX_HEADER_SIZE);
    put32(image + 8, sizeof(image));
    put32(image + 12, 1);
    put32(image + 16, AETHER_AEX_HEADER_SIZE);
    put32(image + 20, 17);
    put32(image + 24, 96);
    put32(image + 28, 0);
    put32(image + 32, 16);
    put16(image + 36, 2);
    image[64] = 0x90;
    reseal(image, sizeof(image));
    if (!aether_aex_validate(image, sizeof(image), &parsed) ||
        parsed.entry_offset != 1 || parsed.code_size != 17 ||
        parsed.data_size != 0 || parsed.bss_size != 16 || parsed.stack_pages != 2) {
        puts("kernel AEX validator rejected a valid image");
        return 1;
    }

    image[64] ^= 1;
    if (aether_aex_validate(image, sizeof(image), &parsed)) {
        puts("kernel AEX validator accepted a checksum mismatch");
        return 1;
    }
    image[64] ^= 1;
    put16(image + 38, 1);
    reseal(image, sizeof(image));
    if (aether_aex_validate(image, sizeof(image), &parsed)) {
        puts("kernel AEX validator accepted nonzero flags");
        return 1;
    }
    put16(image + 38, 0);
    put32(image + 12, 17);
    reseal(image, sizeof(image));
    if (aether_aex_validate(image, sizeof(image), &parsed)) {
        puts("kernel AEX validator accepted an out-of-range entry");
        return 1;
    }
    if (aether_aex_validate(image, AETHER_AEX_HEADER_SIZE - 1u, &parsed)) {
        puts("kernel AEX validator accepted a truncated header");
        return 1;
    }
    put32(image + 8, sizeof(image));
    put32(image + 12, 1);
    put32(image + 16, AETHER_AEX_HEADER_SIZE);
    put32(image + 20, 17);
    put32(image + 24, 96);
    put32(image + 28, 0);
    put16(image + 36, 2);
    put16(image + 38, 0);
    put32(image + 32, AETHER_AEX_MAX_DATA_BSS);
    reseal(image, sizeof(image));
    if (!aether_aex_validate(image, sizeof(image), &parsed) ||
        parsed.bss_size != AETHER_AEX_MAX_DATA_BSS) {
        puts("kernel AEX validator rejected the maximum data+BSS image");
        return 1;
    }
    put32(image + 32, AETHER_AEX_MAX_DATA_BSS + 1u);
    reseal(image, sizeof(image));
    if (aether_aex_validate(image, sizeof(image), &parsed)) {
        puts("kernel AEX validator accepted oversized data+BSS");
        return 1;
    }
    puts("kernel AEX validator tests passed");
    return 0;
}
