#ifndef AETHER_USER_MEMORY_H
#define AETHER_USER_MEMORY_H

#include "vm.h"

#define AETHER_USER_MEMORY_MAX_MAPPINGS 16u
#define AETHER_USER_MEMORY_MAX_PAGES 256u

/* Owned frames remain separate from the page tables in aether_vm_space. */
struct aether_user_mapping {
    uint64_t base;
    uint32_t pages;
    uint64_t frames[AETHER_USER_MEMORY_MAX_PAGES];
};

struct aether_user_memory {
    struct aether_user_mapping mappings[AETHER_USER_MEMORY_MAX_MAPPINGS];
};

/* All operations run under the kernel lock. The caller zero-initializes memory. */
int64_t aether_user_memory_map(struct aether_user_memory *memory,
                               struct aether_vm_space *space, uint64_t pages);
int64_t aether_user_memory_unmap(struct aether_user_memory *memory,
                                 struct aether_vm_space *space, uint64_t base);
/* Call after destroying the address space and completing TLB invalidation. */
bool aether_user_memory_release(struct aether_user_memory *memory);

#endif
