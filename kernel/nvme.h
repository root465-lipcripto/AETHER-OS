#ifndef AETHER_NVME_H
#define AETHER_NVME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool aether_nvme_init(void);
bool aether_nvme_init_next(uint32_t *cursor);
bool aether_nvme_discard_probe(void);
bool aether_nvme_recover(void);
uint64_t aether_nvme_sector_count(void);
uint32_t aether_nvme_lba_size(void);
const char *aether_nvme_model(void);
const char *aether_nvme_error(void);
bool aether_nvme_flush_supported(void);
bool aether_nvme_read_sectors(uint64_t sector, void *data, size_t count);
bool aether_nvme_write_sectors(uint64_t sector, const void *data, size_t count);
bool aether_nvme_flush(void);
bool aether_nvme_irq_active(void);
bool aether_nvme_handle_irq(void);
int aether_nvme_async_start(uint64_t owner, uint64_t sector, size_t count);
int aether_nvme_async_write(uint64_t owner, uint64_t sector, const void *data, size_t count);
int aether_nvme_async_flush(uint64_t owner);
int aether_nvme_async_take(uint64_t owner, size_t offset, void *out, size_t length);
int aether_nvme_async_finish(uint64_t owner);
bool aether_nvme_async_available(uint64_t owner);
bool aether_nvme_async_reassign(uint64_t owner, uint64_t new_owner);
void aether_nvme_async_cancel(uint64_t owner);
void aether_nvme_poll(void);
#endif
