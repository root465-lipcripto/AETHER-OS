#ifndef AETHER_AFS_H
#define AETHER_AFS_H

#include <stdbool.h>
#include <stdint.h>

bool aether_afs_mount_readonly(void);
bool aether_afs_is_mounted(void);
uint64_t aether_afs_block_count(void);

#endif
