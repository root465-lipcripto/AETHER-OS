#include "include/stdlib.h"
#include "include/aether.h"

#define ALIGNMENT 16u
#define MIN_ARENA_PAGES 16u
#define BLOCK_FREE UINT64_C(1)

struct block {
    size_t size;
    struct block *previous, *next;
    uint64_t flags;
};

struct arena {
    struct arena *next;
    size_t pages;
};

_Static_assert(sizeof(struct block) % ALIGNMENT == 0, "block alignment");
_Static_assert(sizeof(struct arena) % ALIGNMENT == 0, "arena alignment");

static struct arena *arenas;
static unsigned heap_lock;

static void lock_heap(void) {
    while (__atomic_exchange_n(&heap_lock, 1u, __ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
}

static void unlock_heap(void) {
    __atomic_store_n(&heap_lock, 0u, __ATOMIC_RELEASE);
}

static size_t aligned_size(size_t size) {
    if (!size) size = 1;
    if (size > SIZE_MAX - (ALIGNMENT - 1u)) return 0;
    return (size + ALIGNMENT - 1u) & ~(size_t)(ALIGNMENT - 1u);
}

static struct block *first_block(struct arena *arena) {
    return (struct block *)(void *)(arena + 1);
}

static void split_block(struct block *block, size_t size) {
    if (block->size - size < sizeof(struct block) + ALIGNMENT) return;
    struct block *tail = (struct block *)((uint8_t *)(block + 1) + size);
    tail->size = block->size - size - sizeof(*tail);
    tail->previous = block;
    tail->next = block->next;
    tail->flags = BLOCK_FREE;
    if (tail->next) tail->next->previous = tail;
    block->next = tail;
    block->size = size;
}

static void merge_next(struct block *block) {
    struct block *next = block->next;
    if (!next || next->flags != BLOCK_FREE) return;
    block->size += sizeof(*next) + next->size;
    block->next = next->next;
    if (block->next) block->next->previous = block;
}

static struct block *find_block(void *pointer, struct arena **owner) {
    for (struct arena *arena = arenas; arena; arena = arena->next) {
        for (struct block *block = first_block(arena); block; block = block->next) {
            if ((void *)(block + 1) == pointer && block->flags != BLOCK_FREE) {
                if (owner) *owner = arena;
                return block;
            }
        }
    }
    return 0;
}

static struct block *new_arena(size_t size) {
    size_t overhead = sizeof(struct arena) + sizeof(struct block);
    size_t limit = (size_t)AETHER_MEMORY_MAX_PAGES * AETHER_PAGE_SIZE;
    if (size > limit - overhead) return 0;
    size_t pages = (size + overhead + AETHER_PAGE_SIZE - 1u) / AETHER_PAGE_SIZE;
    if (pages < MIN_ARENA_PAGES) pages = MIN_ARENA_PAGES;
    int64_t address = aether_call1(AETHER_SYS_MEMORY_MAP, pages);
    if (address <= 0) return 0;
    struct arena *arena = (struct arena *)(uintptr_t)address;
    arena->next = arenas;
    arena->pages = pages;
    arenas = arena;
    struct block *block = first_block(arena);
    block->size = pages * AETHER_PAGE_SIZE - overhead;
    block->previous = 0;
    block->next = 0;
    block->flags = BLOCK_FREE;
    return block;
}

void *malloc(size_t size) {
    size = aligned_size(size);
    if (!size) return 0;
    lock_heap();
    struct block *found = 0;
    for (struct arena *arena = arenas; arena && !found; arena = arena->next)
        for (struct block *block = first_block(arena); block; block = block->next)
            if (block->flags == BLOCK_FREE && block->size >= size) {
                found = block;
                break;
            }
    if (!found) found = new_arena(size);
    if (found) {
        split_block(found, size);
        found->flags = 0;
    }
    unlock_heap();
    return found ? (void *)(found + 1) : 0;
}

void free(void *pointer) {
    if (!pointer) return;
    lock_heap();
    struct arena *owner = 0;
    struct block *block = find_block(pointer, &owner);
    if (block) {
        block->flags = BLOCK_FREE;
        merge_next(block);
        if (block->previous && block->previous->flags == BLOCK_FREE) {
            block = block->previous;
            merge_next(block);
        }
        if (block == first_block(owner) && !block->next) {
            struct arena **link = &arenas;
            while (*link != owner) link = &(*link)->next;
            struct arena *next = owner->next;
            *link = next;
            if (aether_call1(AETHER_SYS_MEMORY_UNMAP, (uintptr_t)owner) != 0) {
                owner->next = next;
                *link = owner;
            }
        }
    }
    unlock_heap();
}

void *calloc(size_t count, size_t size) {
    if (count && size > SIZE_MAX / count) return 0;
    size_t bytes = count * size;
    uint8_t *result = malloc(bytes);
    if (result)
        for (size_t i = 0; i < bytes; ++i) result[i] = 0;
    return result;
}

void *realloc(void *pointer, size_t size) {
    if (!pointer) return malloc(size);
    if (!size) {
        free(pointer);
        return 0;
    }
    lock_heap();
    struct block *block = find_block(pointer, 0);
    size_t old_size = block ? block->size : 0;
    if (block && old_size >= size) {
        unlock_heap();
        return pointer;
    }
    unlock_heap();
    if (!old_size) return 0;
    uint8_t *replacement = malloc(size);
    if (!replacement) return 0;
    for (size_t i = 0; i < old_size; ++i) replacement[i] = ((uint8_t *)pointer)[i];
    free(pointer);
    return replacement;
}
