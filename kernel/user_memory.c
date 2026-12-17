#include "user_memory.h"
#include "memory.h"
#include "syscall.h"

#define USER_HEAP_START (AETHER_VM_USER_BASE + UINT64_C(0x1000000))
#define USER_HEAP_END (AETHER_VM_USER_BASE + UINT64_C(0x10000000))

_Static_assert(AETHER_USER_MEMORY_MAX_MAPPINGS == AETHER_MEMORY_MAX_MAPPINGS,
               "user mapping count must match the syscall ABI");
_Static_assert(AETHER_USER_MEMORY_MAX_PAGES == AETHER_MEMORY_MAX_PAGES,
               "user memory mapping limit must match the syscall ABI");

static bool release_mapping(struct aether_user_mapping *mapping) {
    for (uint32_t i = 0; i < mapping->pages; ++i) {
        if (mapping->frames[i] && !aether_page_free(mapping->frames[i])) return false;
        mapping->frames[i] = 0;
    }
    mapping->base = 0;
    mapping->pages = 0;
    return true;
}

int64_t aether_user_memory_map(struct aether_user_memory *memory,
                               struct aether_vm_space *space, uint64_t pages) {
    if (!memory || !space || !pages || pages > AETHER_USER_MEMORY_MAX_PAGES)
        return -(int64_t)AETHER_SYSERR_EINVAL;
    struct aether_user_mapping *mapping = 0;
    for (uint32_t i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i)
        if (!memory->mappings[i].base) { mapping = &memory->mappings[i]; break; }
    if (!mapping) return -(int64_t)AETHER_SYSERR_EAGAIN;

    /* Search the virtual window, including one guard page on each side. */
    uint64_t size = pages * AETHER_VM_PAGE_SIZE;
    uint64_t base = USER_HEAP_START + AETHER_VM_PAGE_SIZE;
    for (;;) {
        if (base > USER_HEAP_END - AETHER_VM_PAGE_SIZE ||
            size > USER_HEAP_END - AETHER_VM_PAGE_SIZE - base)
            return -(int64_t)AETHER_SYSERR_ENOMEM;
        bool overlap = false;
        for (uint32_t i = 0; i < space->region_count; ++i) {
            const struct aether_vm_region *region = &space->regions[i];
            if (base - AETHER_VM_PAGE_SIZE < region->reserved_end &&
                region->reserved_base < base + size + AETHER_VM_PAGE_SIZE) {
                base = region->reserved_end + AETHER_VM_PAGE_SIZE;
                overlap = true;
                break;
            }
        }
        if (!overlap) break;
    }
    if (!aether_vm_space_region_add(space, base, pages, AETHER_VM_WRITE, 1, 1))
        return -(int64_t)AETHER_SYSERR_ENOMEM;
    mapping->base = base;
    mapping->pages = 0;
    for (uint32_t i = 0; i < pages; ++i) {
        uint64_t frame = aether_page_alloc();
        if (!frame) goto fail;
        mapping->frames[mapping->pages++] = frame;
        if (!aether_vm_space_map_page(space, base + i * AETHER_VM_PAGE_SIZE,
                                      frame, AETHER_VM_WRITE)) goto fail;
    }
    return (int64_t)base;
fail:
    /* Unmap and invalidate before returning any frame to the allocator. */
    if (!aether_vm_space_region_remove(space, base) || !release_mapping(mapping))
        return -(int64_t)AETHER_SYSERR_EIO;
    return -(int64_t)AETHER_SYSERR_ENOMEM;
}

int64_t aether_user_memory_unmap(struct aether_user_memory *memory,
                                 struct aether_vm_space *space, uint64_t base) {
    if (!memory || !space) return -(int64_t)AETHER_SYSERR_EINVAL;
    for (uint32_t i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i) {
        struct aether_user_mapping *mapping = &memory->mappings[i];
        if (!mapping->base || mapping->base != base) continue;
        if (!aether_vm_space_region_remove(space, base) || !release_mapping(mapping))
            return -(int64_t)AETHER_SYSERR_EIO;
        return 0;
    }
    return -(int64_t)AETHER_SYSERR_EINVAL;
}

bool aether_user_memory_release(struct aether_user_memory *memory) {
    for (uint32_t i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i)
        if (memory->mappings[i].base && !release_mapping(&memory->mappings[i])) return false;
    return true;
}
