#ifndef AETHER_KERNEL_IMAGE_FORMAT_H
#define AETHER_KERNEL_IMAGE_FORMAT_H

#include <stddef.h>
#include <stdint.h>

#define AETHER_KERNEL_IMAGE_MAGIC UINT64_C(0x4e52454b48544541)
#define AETHER_KERNEL_IMAGE_VERSION 1u
#define AETHER_KERNEL_ARCH_X86_64 1u
#define AETHER_KERNEL_IMAGE_HASH_OFFSET 48u

struct aether_kernel_image_header {
    uint64_t magic;
    uint32_t version;
    uint32_t header_size;
    uint32_t architecture;
    uint32_t flags;
    uint64_t file_size;
    uint64_t memory_size;
    uint64_t entry_offset;
    uint32_t image_hash;
    uint32_t reserved;
};

_Static_assert(sizeof(struct aether_kernel_image_header) == 56,
               "AETHER kernel image header layout");
_Static_assert(offsetof(struct aether_kernel_image_header, image_hash) ==
                   AETHER_KERNEL_IMAGE_HASH_OFFSET,
               "AETHER kernel image hash offset");

#endif
