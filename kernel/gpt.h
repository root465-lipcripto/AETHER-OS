#ifndef AETHER_GPT_H
#define AETHER_GPT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All offsets and lengths exposed here use 512-byte sectors. */
struct aether_volume {
    uint64_t start, sectors;
    bool gpt;
    uint8_t disk_id[16], partition_id[16];
};
typedef bool (*aether_gpt_read)(void *, uint64_t, void *, size_t);
bool aether_gpt_select(aether_gpt_read read, void *context, uint64_t sectors,
                       uint32_t logical_bytes, const uint8_t *boot_esp, const uint8_t *boot_disk,
                       struct aether_volume *volume);
bool aether_gpt_same(const struct aether_volume *a, const struct aether_volume *b);
#endif
