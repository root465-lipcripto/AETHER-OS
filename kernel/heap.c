#include "heap.h"
#include "vm.h"

#define HEAP_REGION_MAX 16u
#define HEAP_ALIGNMENT UINT64_C(16)
#define HEAP_INITIAL_PAGES UINT64_C(4)
#define HEAP_BLOCK_MAGIC UINT64_C(0x4145544845415031)

struct heap_region;

struct heap_block {
    uint64_t magic;
    uint64_t size;
    struct heap_region *owner;
    struct heap_block *previous;
    struct heap_block *next;
    struct heap_block *free_previous;
    struct heap_block *free_next;
    bool free;
} __attribute__((aligned(16)));

struct heap_region {
    uintptr_t base;
    uintptr_t end;
    struct heap_block *first;
    bool active;
};

_Static_assert(sizeof(struct heap_block) % HEAP_ALIGNMENT == 0,
               "heap block metadata must preserve 16-byte alignment");

static struct heap_region regions[HEAP_REGION_MAX];
static struct heap_block *free_head;
static uint32_t active_regions;
static bool initialized;

static uint64_t align_size(uint64_t size) {
    if (size > UINT64_MAX - (HEAP_ALIGNMENT - 1u)) return 0;
    return (size + HEAP_ALIGNMENT - 1u) & ~(HEAP_ALIGNMENT - 1u);
}

static void free_list_remove(struct heap_block *block) {
    if (block->free_previous) block->free_previous->free_next = block->free_next;
    else free_head = block->free_next;
    if (block->free_next) block->free_next->free_previous = block->free_previous;
    block->free_previous = 0;
    block->free_next = 0;
}

static void free_list_insert(struct heap_block *block) {
    block->free = true;
    block->free_previous = 0;
    block->free_next = free_head;
    if (free_head) free_head->free_previous = block;
    free_head = block;
}

static bool region_create(uint64_t page_count) {
    uint32_t slot = 0;
    while (slot < HEAP_REGION_MAX && regions[slot].active) ++slot;
    if (slot == HEAP_REGION_MAX) return false;

    uintptr_t base = 0;
    if (!aether_vm_kernel_region_create(page_count, AETHER_VM_WRITE, &base))
        return false;
    if (page_count > (UINTPTR_MAX - base) / AETHER_VM_PAGE_SIZE) {
        (void)aether_vm_kernel_region_destroy(base);
        return false;
    }

    struct heap_region *region = &regions[slot];
    region->base = base;
    region->end = base + (uintptr_t)(page_count * AETHER_VM_PAGE_SIZE);
    region->active = true;
    region->first = (struct heap_block *)base;
    struct heap_block *block = region->first;
    block->magic = HEAP_BLOCK_MAGIC;
    block->size = (uint64_t)(region->end - base) - sizeof(*block);
    block->owner = region;
    block->previous = 0;
    block->next = 0;
    block->free_previous = 0;
    block->free_next = 0;
    block->free = true;
    free_list_insert(block);
    ++active_regions;
    return true;
}

bool aether_heap_init(void) {
    if (initialized) return false;
    free_head = 0;
    active_regions = 0;
    for (uint32_t i = 0; i < HEAP_REGION_MAX; ++i)
        regions[i] = (struct heap_region){0};
    initialized = true;
    if (region_create(HEAP_INITIAL_PAGES)) return true;
    initialized = false;
    return false;
}

static bool grow_for(uint64_t size) {
    if (size > UINT64_MAX - sizeof(struct heap_block)) return false;
    uint64_t total = size + sizeof(struct heap_block);
    if (total > UINT64_MAX - (AETHER_VM_PAGE_SIZE - 1u)) return false;
    uint64_t pages = (total + AETHER_VM_PAGE_SIZE - 1u) / AETHER_VM_PAGE_SIZE;
    if (pages < HEAP_INITIAL_PAGES) pages = HEAP_INITIAL_PAGES;
    return region_create(pages);
}

void *aether_heap_alloc(uint64_t size) {
    if (!initialized || size == 0) return 0;
    uint64_t wanted = align_size(size);
    if (wanted == 0) return 0;

    struct heap_block *block = free_head;
    while (block && block->size < wanted) block = block->free_next;
    if (!block) {
        if (!grow_for(wanted)) return 0;
        block = free_head;
        while (block && block->size < wanted) block = block->free_next;
        if (!block) return 0;
    }

    free_list_remove(block);
    uint64_t remainder = block->size - wanted;
    if (remainder >= sizeof(struct heap_block) + HEAP_ALIGNMENT) {
        struct heap_block *split = (struct heap_block *)
            ((uintptr_t)(block + 1) + wanted);
        split->magic = HEAP_BLOCK_MAGIC;
        split->size = remainder - sizeof(*split);
        split->owner = block->owner;
        split->previous = block;
        split->next = block->next;
        split->free_previous = 0;
        split->free_next = 0;
        split->free = true;
        if (split->next) split->next->previous = split;
        block->next = split;
        block->size = wanted;
        free_list_insert(split);
    }
    block->free = false;
    return (void *)(uintptr_t)(block + 1);
}

void *aether_heap_calloc(uint64_t count, uint64_t size) {
    if (count == 0 || size == 0 || size > UINT64_MAX / count) return 0;
    uint64_t total = count * size;
    uint8_t *memory = aether_heap_alloc(total);
    if (!memory) return 0;
    for (uint64_t i = 0; i < total; ++i) memory[i] = 0;
    return memory;
}

static struct heap_region *find_region(uintptr_t address) {
    for (uint32_t i = 0; i < HEAP_REGION_MAX; ++i) {
        if (regions[i].active && address >= regions[i].base &&
            address < regions[i].end) return &regions[i];
    }
    return 0;
}

bool aether_heap_free(void *pointer) {
    if (!initialized || !pointer) return false;
    uintptr_t address = (uintptr_t)pointer;
    if ((address & (HEAP_ALIGNMENT - 1u)) != 0 ||
        address < sizeof(struct heap_block)) return false;
    struct heap_region *region = find_region(address);
    if (!region || address - sizeof(struct heap_block) < region->base) return false;
    struct heap_block *block = region->first;
    while (block && (void *)(uintptr_t)(block + 1) != pointer)
        block = block->next;
    if (!block || block->magic != HEAP_BLOCK_MAGIC || block->owner != region ||
        block->free ||
        block->size > (uint64_t)(region->end - (uintptr_t)(block + 1)))
        return false;

    block->free = true;
    if (block->previous && block->previous->free) {
        struct heap_block *previous = block->previous;
        free_list_remove(previous);
        previous->size += sizeof(*block) + block->size;
        previous->next = block->next;
        if (previous->next) previous->next->previous = previous;
        block->magic = 0;
        block = previous;
    }
    if (block->next && block->next->free) {
        struct heap_block *next = block->next;
        free_list_remove(next);
        block->size += sizeof(*next) + next->size;
        block->next = next->next;
        if (block->next) block->next->previous = block;
        next->magic = 0;
    }

    if (block == region->first && block->next == 0 && active_regions > 1u) {
        uintptr_t base = region->base;
        if (aether_vm_kernel_region_destroy(base)) {
            *region = (struct heap_region){0};
            --active_regions;
            return true;
        }
    }
    free_list_insert(block);
    return true;
}

uint32_t aether_heap_region_count(void) { return active_regions; }

static bool block_has_pattern(const uint8_t *memory, uint64_t size, uint8_t pattern) {
    for (uint64_t i = 0; i < size; ++i)
        if (memory[i] != pattern) return false;
    return true;
}

bool aether_heap_selftest(void) {
    if (!initialized || active_regions != 1u || aether_heap_alloc(0) != 0 ||
        aether_heap_alloc(UINT64_MAX) != 0 ||
        aether_heap_calloc(UINT64_MAX, 2) != 0) return false;

    const uint64_t sizes[] = {1, 17, 4097, 20000};
    const uint8_t patterns[] = {0x31, 0x52, 0x73, 0x94};
    uint8_t *allocations[4] = {0};
    bool valid = true;
    for (uint32_t i = 0; i < 4; ++i) {
        allocations[i] = aether_heap_alloc(sizes[i]);
        if (!allocations[i] ||
            ((uintptr_t)allocations[i] & (HEAP_ALIGNMENT - 1u)) != 0) {
            valid = false;
            break;
        }
        for (uint64_t j = 0; j < sizes[i]; ++j) allocations[i][j] = patterns[i];
    }
    valid = active_regions >= 2u && valid;
    for (uint32_t i = 0; i < 4; ++i)
        if (allocations[i] &&
            !block_has_pattern(allocations[i], sizes[i], patterns[i])) valid = false;
    for (uint32_t i = 4; i != 0; --i)
        if (allocations[i - 1u] && !aether_heap_free(allocations[i - 1u])) valid = false;
    valid = active_regions == 1u && valid;

    uint8_t *first = aether_heap_alloc(64);
    uint8_t *second = aether_heap_alloc(128);
    uint8_t *third = aether_heap_alloc(256);
    valid = first && second && third && valid;
    if (!first || !second || !third) {
        if (third) (void)aether_heap_free(third);
        if (second) (void)aether_heap_free(second);
        if (first) (void)aether_heap_free(first);
        return false;
    }
    valid = aether_heap_free(second) && valid;
    valid = aether_heap_free(first) && valid;
    uint8_t *coalesced = aether_heap_alloc(160);
    valid = coalesced == first && valid;
    valid = !aether_heap_free(coalesced + 1) && valid;
    valid = aether_heap_free(coalesced) && valid;
    valid = !aether_heap_free(coalesced) && valid;
    valid = aether_heap_free(third) && valid;

    uint8_t *zeroed = aether_heap_calloc(16, sizeof(uint32_t));
    if (!zeroed) return false;
    valid = block_has_pattern(zeroed, 16u * sizeof(uint32_t), 0) && valid;
    valid = aether_heap_free(zeroed) && valid;
    return active_regions == 1u && valid;
}
