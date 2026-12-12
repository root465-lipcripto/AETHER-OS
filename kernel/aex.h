#ifndef AETHER_AEX_H
#define AETHER_AEX_H

#include <stdbool.h>
#include <stdint.h>

#define AETHER_AEX_HEADER_SIZE 64u
#define AETHER_AEX_MAX_IMAGE (1024u * 1024u)
#define AETHER_AEX_MAX_CODE (256u * 1024u)
#define AETHER_AEX_MAX_DATA_BSS (256u * 1024u)
#define AETHER_AEX_MAX_STACK_PAGES 8u

struct aether_aex_image {
    uint32_t entry_offset;
    uint32_t code_offset;
    uint32_t code_size;
    uint32_t data_offset;
    uint32_t data_size;
    uint32_t bss_size;
    uint16_t stack_pages;
};

bool aether_aex_validate(const uint8_t *bytes, uint64_t size,
                         struct aether_aex_image *image_out);

#endif
