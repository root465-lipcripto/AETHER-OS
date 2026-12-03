#include "aex.h"

static uint16_t load16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t load32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t crc_update(uint32_t crc, const uint8_t *bytes, uint64_t size) {
    for (uint64_t i = 0; i < size; ++i) {
        uint8_t byte = (i >= 40u && i < 44u) ? 0 : bytes[i];
        crc ^= byte;
        for (uint32_t bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return crc;
}

bool aether_aex_validate(const uint8_t *bytes, uint64_t size,
                         struct aether_aex_image *image_out) {
    if (!bytes || !image_out || size < AETHER_AEX_HEADER_SIZE ||
        size > AETHER_AEX_MAX_IMAGE) return false;
    if (bytes[0] != 'A' || bytes[1] != 'E' || bytes[2] != 'X' || bytes[3] != '1' ||
        load16(bytes + 4) != 1u || load16(bytes + 6) != AETHER_AEX_HEADER_SIZE ||
        load32(bytes + 8) != size || load16(bytes + 36) < 1u ||
        load16(bytes + 36) > AETHER_AEX_MAX_STACK_PAGES || load16(bytes + 38) != 0)
        return false;
    for (uint32_t i = 44; i < AETHER_AEX_HEADER_SIZE; ++i)
        if (bytes[i] != 0) return false;

    uint32_t entry = load32(bytes + 12);
    uint32_t code_offset = load32(bytes + 16);
    uint32_t code_size = load32(bytes + 20);
    uint32_t data_offset = load32(bytes + 24);
    uint32_t data_size = load32(bytes + 28);
    uint32_t bss_size = load32(bytes + 32);
    uint16_t stack_pages = load16(bytes + 36);
    uint64_t wanted_data_offset =
        ((uint64_t)code_offset + code_size + 15u) & ~UINT64_C(15);
    if (code_offset != AETHER_AEX_HEADER_SIZE || code_size == 0 ||
        code_size > AETHER_AEX_MAX_CODE || entry >= code_size ||
        (uint64_t)data_size + bss_size > AETHER_AEX_MAX_DATA_BSS ||
        data_offset != wanted_data_offset ||
        (uint64_t)data_offset + data_size != size) return false;
    for (uint64_t i = (uint64_t)code_offset + code_size; i < data_offset; ++i)
        if (bytes[i] != 0) return false;
    if (~crc_update(UINT32_MAX, bytes, size) != load32(bytes + 40)) return false;

    *image_out = (struct aether_aex_image){
        .entry_offset = entry,
        .code_offset = code_offset,
        .code_size = code_size,
        .data_offset = data_offset,
        .data_size = data_size,
        .bss_size = bss_size,
        .stack_pages = stack_pages,
    };
    return true;
}
