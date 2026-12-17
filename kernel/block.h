#ifndef AETHER_BLOCK_H
#define AETHER_BLOCK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One selected boot volume. Calls are serialized by the kernel lock. */
bool aether_block_init(void);
/* Set once before initialization when UEFI booted from a GPT ESP. */
void aether_block_set_boot_esp(const uint8_t guid[16]);
void aether_block_set_boot_disk(const uint8_t guid[16]);
bool aether_block_recover(void);
const char *aether_block_name(void);
bool aether_block_layout_rejected(void);
uint64_t aether_block_sector_count(void);
bool aether_block_flush_supported(void);
bool aether_block_read_sectors(uint64_t sector, void *data, size_t count);
bool aether_block_write_sectors(uint64_t sector, const void *data, size_t count);
bool aether_block_flush(void);
bool aether_block_prefetch(uint64_t sector, size_t count);
int aether_block_async_start(uint64_t owner, uint64_t sector, size_t count);
int aether_block_async_write(uint64_t owner, uint64_t sector, const void *data, size_t count);
int aether_block_async_flush(uint64_t owner);
int aether_block_async_take(uint64_t owner, size_t offset, void *out, size_t length);
int aether_block_async_finish(uint64_t owner);
bool aether_block_async_available(uint64_t owner);
bool aether_block_async_reassign(uint64_t owner, uint64_t new_owner);
void aether_block_async_cancel(uint64_t owner);
void aether_block_poll(void);
#endif
