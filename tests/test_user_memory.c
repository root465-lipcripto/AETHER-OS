#include "user_memory.h"
#include "syscall.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned allocated, alloc_calls, map_calls, fail_alloc, fail_map;
static bool live[4097], mapped[4097], destroyed;

uint64_t aether_page_alloc(void) {
    if (++alloc_calls == fail_alloc) return 0;
    for (unsigned i = 1; i < 4097; ++i) {
        if (!live[i]) {
            live[i] = true;
            ++allocated;
            return (uint64_t)i * AETHER_VM_PAGE_SIZE;
        }
    }
    return 0;
}
bool aether_page_free(uint64_t address) {
    unsigned i = (unsigned)(address / AETHER_VM_PAGE_SIZE);
    assert(address % AETHER_VM_PAGE_SIZE == 0 && i && i < 4097 && live[i]);
    assert(!mapped[i] || destroyed);
    live[i] = mapped[i] = false;
    --allocated;
    return true;
}
bool aether_vm_space_region_add(struct aether_vm_space *space, uint64_t base,
                                 uint64_t pages, uint64_t flags,
                                 uint32_t before, uint32_t after) {
    if (space->region_count == AETHER_VM_REGION_MAX) return false;
    struct aether_vm_region region = {
        base - before * AETHER_VM_PAGE_SIZE, base,
        base + pages * AETHER_VM_PAGE_SIZE,
        base + (pages + after) * AETHER_VM_PAGE_SIZE, flags
    };
    for (unsigned i = 0; i < space->region_count; ++i)
        if (region.reserved_base < space->regions[i].reserved_end &&
            space->regions[i].reserved_base < region.reserved_end) return false;
    space->regions[space->region_count++] = region;
    return true;
}
static uint64_t virtual_pages[4097];
bool aether_vm_space_map_page(struct aether_vm_space *space, uint64_t base,
                               uint64_t frame, uint64_t flags) {
    (void)space;
    assert(flags == AETHER_VM_WRITE);
    if (++map_calls == fail_map) return false;
    unsigned i = (unsigned)(frame / AETHER_VM_PAGE_SIZE);
    assert(live[i] && !mapped[i]);
    mapped[i] = true;
    virtual_pages[i] = base;
    return true;
}
bool aether_vm_space_region_remove(struct aether_vm_space *space, uint64_t base) {
    for (unsigned i = 0; i < space->region_count; ++i) {
        struct aether_vm_region r = space->regions[i];
        if (r.base != base) continue;
        for (unsigned j = 1; j < 4097; ++j)
            if (mapped[j] && virtual_pages[j] >= r.base && virtual_pages[j] < r.end)
                mapped[j] = false;
        for (unsigned j = i + 1; j < space->region_count; ++j)
            space->regions[j - 1] = space->regions[j];
        --space->region_count;
        return true;
    }
    return false;
}

int main(void) {
    struct aether_user_memory memory = {0};
    struct aether_vm_space space = {0};
    assert(aether_user_memory_map(&memory, &space, 0) == -(int64_t)AETHER_SYSERR_EINVAL);
    assert(aether_user_memory_map(&memory, &space, AETHER_USER_MEMORY_MAX_PAGES + 1) ==
           -(int64_t)AETHER_SYSERR_EINVAL);
    fail_alloc = 3;
    assert(aether_user_memory_map(&memory, &space, 4) == -(int64_t)AETHER_SYSERR_ENOMEM);
    assert(!allocated && !space.region_count);
    fail_alloc = 0;
    fail_map = map_calls + 3;
    assert(aether_user_memory_map(&memory, &space, 4) == -(int64_t)AETHER_SYSERR_ENOMEM);
    assert(!allocated && !space.region_count);
    fail_map = 0;
    int64_t bases[AETHER_USER_MEMORY_MAX_MAPPINGS];
    for (unsigned i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i) {
        bases[i] = aether_user_memory_map(&memory, &space, i + 1);
        assert(bases[i] > 0);
        if (i) assert(bases[i] > bases[i - 1]);
    }
    assert(aether_user_memory_map(&memory, &space, 1) == -(int64_t)AETHER_SYSERR_EAGAIN);
    assert(aether_user_memory_unmap(&memory, &space, bases[0] + 1) == -(int64_t)AETHER_SYSERR_EINVAL);
    assert(aether_user_memory_unmap(&memory, &space, bases[0]) == 0);
    assert(aether_user_memory_map(&memory, &space, 1) == bases[0]);
    for (unsigned i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i)
        assert(aether_user_memory_unmap(&memory, &space, bases[i]) == 0);
    assert(!allocated && !space.region_count);
    assert(aether_user_memory_map(&memory, &space, 3) > 0);
    destroyed = true;
    assert(aether_user_memory_release(&memory) && !allocated);
    puts("user memory allocation and rollback tests passed");
    return 0;
}
