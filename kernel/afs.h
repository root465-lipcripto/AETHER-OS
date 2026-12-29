#ifndef AETHER_AFS_H
#define AETHER_AFS_H

#include <stdbool.h>
#include <stdint.h>

struct aether_afs_file {
    uint32_t inode_id;
    uint64_t size;
};
struct aether_afs_space_info {
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint32_t block_size;
    uint32_t reserved;
};

bool aether_afs_mount(void);
bool aether_afs_is_mounted(void);
uint64_t aether_afs_block_count(void);
bool aether_afs_get_space(struct aether_afs_space_info *info);
bool aether_afs_file_lookup(const char *name, struct aether_afs_file *file_out);
int aether_afs_path_lookup(const char *path, struct aether_afs_file *file_out);
int aether_afs_path_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_out);
int aether_afs_path_mkdir(const char *path);
int aether_afs_mkdir_begin(uint64_t owner, const char *path);
int aether_afs_path_write(const char *path, const void *data, uint64_t size);
int aether_afs_path_write_begin(uint64_t owner, const char *path, const void *data, uint64_t size);
int aether_afs_path_mutation(const char *source, const char *destination);
int aether_afs_path_mutation_begin(uint64_t owner, const char *source, const char *destination);
bool aether_afs_file_read(const struct aether_afs_file *file, uint64_t offset,
                          void *buffer, uint32_t capacity, uint32_t *bytes_read_out);
/* Snapshot the validated contiguous extent while the kernel lock is held. */
bool aether_afs_read_extent(const struct aether_afs_file *file, uint64_t *start,
                             uint64_t *generation);
uint64_t aether_afs_generation(void);
bool aether_afs_file_write(const char *name, const void *data, uint64_t size);
/* Rename a root entry without replacing an existing destination. */
int aether_afs_file_rename(const char *source, const char *destination);
int aether_afs_rename_begin(uint64_t owner, const char *source, const char *destination);
int aether_afs_file_delete(const char *name);
int aether_afs_delete_begin(uint64_t owner, const char *name);
/* One task-owned transaction, serialized against other filesystem operations. */
bool aether_afs_write_busy(void);
bool aether_afs_write_owned(uint64_t owner);
bool aether_afs_write_begin(uint64_t owner, const char *name, const void *data, uint64_t size);
int aether_afs_write_step(uint64_t owner);
void aether_afs_write_cancel(uint64_t owner);
void aether_afs_write_pump(uint64_t ticks);
bool aether_afs_recover_if_needed(void);
void aether_afs_device_failed(void);
bool aether_afs_list(char *buffer, uint32_t capacity, uint32_t *bytes_out);
bool aether_afs_file_selftest(void);

#endif
