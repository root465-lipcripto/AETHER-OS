#include "afs.h"

#include "block.h"
#include "virtio_blk.h"

#define AFS_BLOCK_SIZE 4096u
#define AFS_SECTORS_PER_BLOCK 8u
#define AFS_INODE_SIZE 128u
#define AFS_MAX_INODES 4096u
#define AFS_MAX_BLOCKS (UINT64_C(1) << 20)
#define AFS_MAX_BITMAP_BLOCKS ((AFS_MAX_BLOCKS + 32767u) / 32768u)
#define AFS_CRC_SUPER_OFFSET 104u
#define AFS_CRC_INODE_OFFSET 124u
#define AFS_CRC_DIR_OFFSET 60u
#define AFS_JOURNAL_BLOCKS 40u
#define AFS_JOURNAL_CRC_OFFSET 500u
#define AFS_MAX_PATH_DEPTH 16u

static const uint8_t super_magic[8] = {'A','E','T','H','E','R','F','S'};
static const uint8_t inode_magic[4] = {'A','I','N','O'};
static const uint8_t directory_magic[4] = {'A','D','I','R'};
static const uint8_t journal_magic[8] = {'A','F','S','J','N','L','1',0};
static uint8_t superblock[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t scratch[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t file_read_batch[4u * AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t directory_copy[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t path_directory[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t mutation_directories[3][AFS_BLOCK_SIZE] __attribute__((aligned(16)));
/* The filesystem lock serializes subtree validation during directory moves. */
static struct {
    uint64_t block;
    uint32_t id, parent, depth;
} directory_walk[AFS_MAX_INODES];
static uint8_t directory_seen[(AFS_MAX_INODES + 7u) / 8u];
/* Rebuilt on mount and updated only after a successful journal publication. */
static uint8_t cached_directory[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t cached_inodes[AFS_MAX_INODES * AFS_INODE_SIZE] __attribute__((aligned(16)));
static uint8_t allocation_bitmap[AFS_MAX_BITMAP_BLOCKS * AFS_BLOCK_SIZE];
static uint8_t transaction_bitmap[AFS_MAX_BITMAP_BLOCKS * AFS_BLOCK_SIZE];
static uint8_t journal_payloads[38][AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t journal_headers[2][AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static bool mounted;
static uint64_t mounted_blocks;
static uint64_t mounted_inode_start;
static uint64_t mounted_inode_count;
static uint64_t mounted_data_start;
static uint64_t mounted_file_data_start;
static uint64_t mounted_journal_start;
static uint64_t mounted_journal_blocks;
static uint64_t mounted_root_dir;
static uint64_t mounted_backup;
static uint64_t mounted_bitmap_blocks;
static uint64_t journal_sequence;
static bool mounted_journaled;
static bool mounted_hierarchical;
static uint64_t filesystem_generation;
static uint64_t journal_targets[38];

static bool load_file_inode(uint32_t inode_id, uint64_t *size_out,
                            uint64_t *extent_start_out, uint64_t *extent_blocks_out);

static bool bytes_equal(const uint8_t *left, const uint8_t *right, uint32_t length) {
    for (uint32_t i = 0; i < length; ++i)
        if (left[i] != right[i]) return false;
    return true;
}

static uint16_t get16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}
static uint32_t crc_update(uint32_t crc, const uint8_t *data, uint32_t length,
                           uint32_t zero_start, uint32_t zero_end) {
    for (uint32_t i = 0; i < length; ++i) {
        uint8_t byte = (i >= zero_start && i < zero_end) ? 0 : data[i];
        crc ^= byte;
        for (uint32_t bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return crc;
}
static uint32_t crc32(const uint8_t *data, uint32_t length,
                      uint32_t zero_start, uint32_t zero_end) {
    return ~crc_update(UINT32_MAX, data, length, zero_start, zero_end);
}

static bool read_fs_block(uint64_t block, uint8_t *output) {
    if (!output || block >= mounted_blocks) return false;
    return aether_block_read_sectors(block * AFS_SECTORS_PER_BLOCK,
                                         output, AFS_SECTORS_PER_BLOCK);
}

static bool write_fs_block(uint64_t block, const uint8_t *input) {
    if (!input || block >= mounted_blocks) return false;
    return aether_block_write_sectors(block * AFS_SECTORS_PER_BLOCK,
                                          input, AFS_SECTORS_PER_BLOCK);
}

static void journal_header(uint8_t *header, uint32_t state, uint32_t count,
                           uint64_t sequence) {
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) header[i] = 0;
    for (uint32_t i = 0; i < sizeof(journal_magic); ++i) header[i] = journal_magic[i];
    header[8] = 1;
    header[12] = (uint8_t)state;
    header[24] = (uint8_t)count;
    header[25] = (uint8_t)(count >> 8);
    header[26] = (uint8_t)(count >> 16);
    header[27] = (uint8_t)(count >> 24);
    for (uint32_t i = 0; i < 8; ++i) header[16 + i] = (uint8_t)(sequence >> (i * 8u));
    for (uint32_t index = 0; index < count; ++index) {
        uint64_t target = journal_targets[index];
        for (uint32_t i = 0; i < 8; ++i)
            header[32u + index * 8u + i] = (uint8_t)(target >> (i * 8u));
        uint32_t crc = crc32(journal_payloads[index], AFS_BLOCK_SIZE,
                             UINT32_MAX, UINT32_MAX);
        for (uint32_t i = 0; i < 4; ++i)
            header[344u + index * 4u + i] = (uint8_t)(crc >> (i * 8u));
    }
    uint32_t crc = crc32(header, AFS_BLOCK_SIZE, AFS_JOURNAL_CRC_OFFSET,
                         AFS_JOURNAL_CRC_OFFSET + 4u);
    for (uint32_t i = 0; i < 4; ++i)
        header[AFS_JOURNAL_CRC_OFFSET + i] = (uint8_t)(crc >> (i * 8u));
}

static bool journal_header_valid(const uint8_t *header) {
    return bytes_equal(header, journal_magic, sizeof(journal_magic)) &&
        get32(header + 8) == 1u &&
        crc32(header, AFS_BLOCK_SIZE, AFS_JOURNAL_CRC_OFFSET,
              AFS_JOURNAL_CRC_OFFSET + 4u) == get32(header + AFS_JOURNAL_CRC_OFFSET);
}

static bool metadata_target(uint64_t block) {
    return block == 0 || block == mounted_backup || block == mounted_root_dir ||
        (block >= 1 && block < 1 + mounted_bitmap_blocks) ||
        (block >= mounted_inode_start &&
         block < mounted_inode_start + (mounted_inode_count * AFS_INODE_SIZE +
                                         AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE);
}

static bool validate_metadata(uint32_t count) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported() ||
        count == 0 || count > 38u) return false;
    for (uint32_t i = 0; i < count; ++i) {
        if (!metadata_target(journal_targets[i])) return false;
        for (uint32_t j = 0; j < i; ++j)
            if (journal_targets[i] == journal_targets[j]) return false;
    }
    return true;
}

static bool commit_metadata(uint32_t count) {
    if (!validate_metadata(count)) return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!write_fs_block(mounted_journal_start + 2u + i, journal_payloads[i]))
            return false;
    if (!aether_block_flush()) return false;
    uint64_t next_sequence = journal_sequence + 1u;
    uint64_t prepared_slot = next_sequence & 1u;
    journal_header(scratch, 1, count, next_sequence);
    if (!write_fs_block(mounted_journal_start + prepared_slot, scratch)) {
        mounted = false;
        return false;
    }
    if (!aether_block_flush()) { mounted = false; return false; }
    for (uint32_t i = 0; i < count; ++i)
        if (!write_fs_block(journal_targets[i], journal_payloads[i])) {
            mounted = false;
            return false;
        }
    if (!aether_block_flush()) {
        mounted = false;
        return false;
    }
    ++journal_sequence;
    journal_header(scratch, 0, 0, journal_sequence);
    if (!write_fs_block(mounted_journal_start + (prepared_slot ^ 1u), scratch) ||
        !aether_block_flush()) {
        mounted = false;
        return false;
    }
    if (!write_fs_block(mounted_journal_start + prepared_slot, scratch) ||
        !aether_block_flush()) {
        mounted = false;
        return false;
    }
    return true;
}

static void set32(uint8_t *p, uint32_t value) {
    for (uint32_t i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (i * 8u));
}
static void set64(uint8_t *p, uint64_t value) {
    for (uint32_t i = 0; i < 8; ++i) p[i] = (uint8_t)(value >> (i * 8u));
}
static void stage_block(uint32_t index, uint64_t block, const uint8_t *payload) {
    journal_targets[index] = block;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
        journal_payloads[index][i] = payload[i];
}
static bool bit_is_set(const uint8_t *bitmap, uint64_t block) {
    return (bitmap[block >> 3] & (1u << (block & 7u))) != 0;
}
static void set_bit(uint8_t *bitmap, uint64_t block, bool value) {
    uint8_t mask = (uint8_t)(1u << (block & 7u));
    if (value) bitmap[block >> 3] |= mask;
    else bitmap[block >> 3] &= (uint8_t)~mask;
}

struct afs_write_plan {
    char name[57];
    uint64_t size, needed, new_start, file_size;
    uint32_t name_length, entry_count, entry_offset, inode_id, parent_inode, second_parent;
    uint32_t moved_directory;
    bool is_new, rename, deletion, mkdir, path_write, path_mutation;
};

#define AFS_ASYNC_WRITE_MAX 65536u
/* Task handles reserve UINT64_MAX for an abandoned transaction. */
#define AFS_RECOVERY_OWNER UINT64_MAX
enum write_phase {
    WRITE_DATA, WRITE_DATA_FLUSH, WRITE_JOURNAL, WRITE_JOURNAL_FLUSH,
    WRITE_PREPARE, WRITE_PREPARE_FLUSH, WRITE_TARGET, WRITE_TARGET_FLUSH,
    WRITE_CLEAR_OTHER, WRITE_CLEAR_OTHER_FLUSH, WRITE_CLEAR_SLOT, WRITE_CLEAR_SLOT_FLUSH
};
static bool recovery_needed;
static struct {
    uint64_t owner, progress;
    uint32_t chunk, count, index;
    uint64_t sequence, deadline;
    enum write_phase phase;
    bool submitted, journal_started, detached;
    struct afs_write_plan plan;
    uint8_t data[AFS_ASYNC_WRITE_MAX + AFS_BLOCK_SIZE];
    uint8_t block[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
} write_operation;

static int resolve_path(const char *path, bool directory, uint32_t *id_out, uint64_t *block_out);
static bool load_directory_inode(uint32_t id, uint64_t *block_out);
static bool read_path_directory(uint32_t id, uint32_t parent, uint64_t block);

static bool prepare_write(const char *name, const void *data, uint64_t size,
                          struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported() ||
        !name || (!data && size != 0)) return false;
    /* Invalidate readers before any part of a replacement can reach disk. */
    ++filesystem_generation;
    uint32_t name_length = 0;
    while (name_length <= 56u && name[name_length] != '\0') {
        if (name[name_length] == '/') return false;
        ++name_length;
    }
    if (name_length == 0 || name_length > 56u ||
        (name_length == 1 && name[0] == '.') ||
        (name_length == 2 && name[0] == '.' && name[1] == '.')) return false;
    if (size > UINT32_MAX) return false;
    uint64_t needed = (size + AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE;
    if (needed > mounted_backup - mounted_file_data_start) return false;

    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) directory_copy[i] = cached_directory[i];
    if (!bytes_equal(directory_copy, directory_magic, sizeof(directory_magic)) ||
        crc32(directory_copy, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u) !=
            get32(directory_copy + AFS_CRC_DIR_OFFSET)) return false;
    uint32_t entry_count = get32(directory_copy + 8);
    if (entry_count < 2 || entry_count > 63) return false;
    uint32_t entry_offset = 0;
    uint32_t inode_id = 0;
    uint64_t old_start = 0, old_blocks = 0;
    for (uint32_t index = 2; index < entry_count; ++index) {
        uint32_t at = 64u + index * 64u;
        uint8_t stored_length = directory_copy[at + 5u];
        if (stored_length == name_length &&
            bytes_equal(directory_copy + at + 8u, (const uint8_t *)name, name_length)) {
            inode_id = get32(directory_copy + at);
            entry_offset = at;
            struct aether_afs_file old_file = {inode_id, 0};
            if (!load_file_inode(inode_id, &old_file.size, &old_start, &old_blocks)) return false;
            break;
        }
    }
    bool is_new = inode_id == 0;
    if (is_new) {
        if (entry_count >= 63) return false;
        for (uint32_t candidate = 2; candidate <= mounted_inode_count; ++candidate) {
            bool used = false;
            for (uint32_t index = 2; index < entry_count; ++index)
                if (get32(directory_copy + 64u + index * 64u) == candidate) used = true;
            if (used) continue;
            uint64_t inode_offset = (uint64_t)(candidate - 1u) * AFS_INODE_SIZE;
            const uint8_t *candidate_inode = cached_inodes + inode_offset;
            if (!bytes_equal(candidate_inode, inode_magic, sizeof(inode_magic))) {
                inode_id = candidate;
                break;
            }
        }
        if (inode_id == 0) return false;
        entry_offset = 64u + entry_count * 64u;
    }

    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        transaction_bitmap[i] = allocation_bitmap[i];
    uint64_t new_start = 0;
    if (needed) {
        bool found = false;
        for (uint64_t start = mounted_file_data_start;
             start <= mounted_backup - needed; ++start) {
            uint64_t length = 0;
            while (length < needed && !bit_is_set(transaction_bitmap, start + length)) ++length;
            if (length == needed) { new_start = start; found = true; break; }
            start += length;
        }
        if (!found) return false;
        for (uint64_t i = 0; i < needed; ++i) set_bit(transaction_bitmap, new_start + i, true);
    }
    for (uint64_t i = 0; i < old_blocks; ++i) set_bit(transaction_bitmap, old_start + i, false);

    plan->size = size;
    plan->needed = needed;
    plan->new_start = new_start;
    plan->name_length = name_length;
    plan->entry_count = entry_count;
    plan->entry_offset = entry_offset;
    plan->inode_id = inode_id;
    plan->is_new = is_new;
    plan->rename = false;
    plan->deletion = false;
    plan->mkdir = false;
    plan->path_write = false;
    plan->path_mutation = false;
    for (uint32_t i = 0; i <= name_length; ++i) plan->name[i] = name[i];
    return true;
}

static bool stage_allocation_metadata(uint32_t count, uint32_t *count_out, bool enable_dirs) {
    uint32_t bitmap_crc_state = UINT32_MAX;
    for (uint64_t block_index = 0; block_index < mounted_bitmap_blocks; ++block_index) {
        uint8_t *bitmap_block = transaction_bitmap + block_index * AFS_BLOCK_SIZE;
        bitmap_crc_state = crc_update(bitmap_crc_state, bitmap_block, AFS_BLOCK_SIZE,
                                      UINT32_MAX, UINT32_MAX);
    }
    uint32_t bitmap_crc = ~bitmap_crc_state;
    for (uint64_t block_index = 0; block_index < mounted_bitmap_blocks; ++block_index)
        if (!bytes_equal(transaction_bitmap + block_index * AFS_BLOCK_SIZE,
                         allocation_bitmap + block_index * AFS_BLOCK_SIZE, AFS_BLOCK_SIZE))
            stage_block(count++, 1u + block_index,
                        transaction_bitmap + block_index * AFS_BLOCK_SIZE);
    uint8_t updated_super[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) updated_super[i] = superblock[i];
    set32(updated_super + 108, bitmap_crc);
    if (enable_dirs) set64(updated_super + 96, 3);
    set32(updated_super + AFS_CRC_SUPER_OFFSET, 0);
    set32(updated_super + AFS_CRC_SUPER_OFFSET,
          crc32(updated_super, AFS_BLOCK_SIZE, AFS_CRC_SUPER_OFFSET, AFS_CRC_SUPER_OFFSET + 4u));
    stage_block(count++, 0, updated_super);
    stage_block(count++, mounted_backup, updated_super);
    if (!validate_metadata(count)) return false;
    *count_out = count;
    return true;
}

static uint8_t *stage_inode_update(uint32_t id, uint32_t *count) {
    uint64_t offset = (uint64_t)(id - 1u) * AFS_INODE_SIZE;
    uint64_t block = mounted_inode_start + offset / AFS_BLOCK_SIZE;
    for (uint32_t i = 0; i < *count; ++i)
        if (journal_targets[i] == block) return journal_payloads[i] + offset % AFS_BLOCK_SIZE;
    uint32_t index = (*count)++;
    stage_block(index, block, cached_inodes + offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE);
    return journal_payloads[index] + offset % AFS_BLOCK_SIZE;
}

static bool stage_metadata(const struct afs_write_plan *plan, uint32_t *count_out) {
    if (plan->path_mutation) {
        ++filesystem_generation;
        uint32_t count = 0, written = 0;
        if (plan->deletion) {
            uint8_t *inode = stage_inode_update(plan->inode_id, &count);
            for (uint32_t i = 0; i < AFS_INODE_SIZE; ++i) inode[i] = 0;
        }
        uint32_t parents[2] = {plan->parent_inode, plan->second_parent};
        for (uint32_t slot = 0; slot < 2 && parents[slot]; ++slot) {
            if (parents[slot] == 1) {
                stage_block(count++, mounted_root_dir, mutation_directories[slot]);
            } else {
                uint8_t *inode = stage_inode_update(parents[slot], &count);
                set64(inode + 48, plan->new_start + written++);
                set32(inode + AFS_CRC_INODE_OFFSET,
                      crc32(inode, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
            }
        }
        if (plan->moved_directory) {
            uint8_t *inode = stage_inode_update(plan->moved_directory, &count);
            set64(inode + 48, plan->new_start + written);
            set32(inode + AFS_CRC_INODE_OFFSET,
                  crc32(inode, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
        }
        return stage_allocation_metadata(count, count_out, true);
    }
    if (plan->mkdir) {
        ++filesystem_generation;
        uint64_t offset = (uint64_t)(plan->inode_id - 1u) * AFS_INODE_SIZE;
        uint64_t inode_block = mounted_inode_start + offset / AFS_BLOCK_SIZE;
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            scratch[i] = cached_inodes[offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE + i];
        uint8_t *inode = scratch + offset % AFS_BLOCK_SIZE;
        for (uint32_t i = 0; i < AFS_INODE_SIZE; ++i) inode[i] = 0;
        inode[0] = 'A'; inode[1] = 'I'; inode[2] = 'N'; inode[3] = 'O';
        inode[4] = 1; inode[6] = 2;
        set32(inode + 12, 0755); set32(inode + 24, 2); set32(inode + 28, 1);
        set64(inode + 32, AFS_BLOCK_SIZE); set64(inode + 40, 1);
        set64(inode + 48, plan->new_start); set64(inode + 56, 1);
        set32(inode + AFS_CRC_INODE_OFFSET,
              crc32(inode, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
        uint32_t count = 0;
        if (plan->parent_inode != 1) {
            uint64_t parent_offset = (uint64_t)(plan->parent_inode - 1u) * AFS_INODE_SIZE;
            uint64_t parent_block = mounted_inode_start + parent_offset / AFS_BLOCK_SIZE;
            if (parent_block != inode_block) {
                stage_block(count++, inode_block, scratch);
                for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
                    scratch[i] = cached_inodes[parent_offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE + i];
            }
            uint8_t *parent = scratch + parent_offset % AFS_BLOCK_SIZE;
            set64(parent + 48, plan->new_start + 1u);
            set32(parent + AFS_CRC_INODE_OFFSET,
                  crc32(parent, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
            stage_block(count++, parent_block, scratch);
        } else {
            stage_block(count++, inode_block, scratch);
            stage_block(count++, mounted_root_dir, write_operation.data + AFS_BLOCK_SIZE);
        }
        return stage_allocation_metadata(count, count_out, true);
    }
    if (plan->deletion) {
        ++filesystem_generation;
        uint64_t inode_offset = (uint64_t)(plan->inode_id - 1u) * AFS_INODE_SIZE;
        uint64_t inode_block = mounted_inode_start + inode_offset / AFS_BLOCK_SIZE;
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            scratch[i] = cached_inodes[inode_offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE + i];
        for (uint32_t i = 0; i < AFS_INODE_SIZE; ++i)
            scratch[inode_offset % AFS_BLOCK_SIZE + i] = 0;
        stage_block(0, inode_block, scratch);
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = cached_directory[i];
        uint32_t last = 64u + (plan->entry_count - 1u) * 64u;
        for (uint32_t i = plan->entry_offset; i < last; ++i) scratch[i] = scratch[i + 64u];
        for (uint32_t i = 0; i < 64u; ++i) scratch[last + i] = 0;
        set32(scratch + 8, plan->entry_count - 1u);
        set32(scratch + AFS_CRC_DIR_OFFSET, 0);
        set32(scratch + AFS_CRC_DIR_OFFSET,
              crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
        stage_block(1, mounted_root_dir, scratch);
        return stage_allocation_metadata(2, count_out, false);
    }
    if (plan->rename) {
        ++filesystem_generation;
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = cached_directory[i];
        uint32_t at = plan->entry_offset;
        scratch[at + 5u] = (uint8_t)plan->name_length;
        for (uint32_t i = 0; i < 56u; ++i)
            scratch[at + 8u + i] = i < plan->name_length ? (uint8_t)plan->name[i] : 0;
        set32(scratch + AFS_CRC_DIR_OFFSET, 0);
        set32(scratch + AFS_CRC_DIR_OFFSET,
              crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
        stage_block(0, mounted_root_dir, scratch);
        /* Keep the superblocks last, as required by publish_metadata. */
        stage_block(1, 0, superblock);
        stage_block(2, mounted_backup, superblock);
        if (!validate_metadata(3)) return false;
        *count_out = 3;
        return true;
    }
    const char *name = plan->name;
    uint64_t size = plan->path_write ? plan->file_size : plan->size;
    uint64_t needed = plan->needed, new_start = plan->new_start;
    uint32_t name_length = plan->name_length, entry_count = plan->entry_count;
    uint32_t entry_offset = plan->entry_offset, inode_id = plan->inode_id;
    bool is_new = plan->is_new;
    ++filesystem_generation;
    uint64_t inode_byte_offset = (uint64_t)(inode_id - 1u) * AFS_INODE_SIZE;
    uint64_t inode_block = mounted_inode_start + inode_byte_offset / AFS_BLOCK_SIZE;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
        scratch[i] = cached_inodes[inode_byte_offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE + i];
    uint8_t *inode = scratch + inode_byte_offset % AFS_BLOCK_SIZE;
    for (uint32_t i = 0; i < AFS_INODE_SIZE; ++i) inode[i] = 0;
    inode[0] = 'A'; inode[1] = 'I'; inode[2] = 'N'; inode[3] = 'O';
    inode[4] = 1; inode[6] = 1;
    set32(inode + 12, 0644); set32(inode + 24, 1); set32(inode + 28, needed ? 1u : 0u);
    set64(inode + 32, size); set64(inode + 40, 1);
    set64(inode + 48, needed ? new_start : 0); set64(inode + 56, needed);
    set32(inode + AFS_CRC_INODE_OFFSET, 0);
    set32(inode + AFS_CRC_INODE_OFFSET,
          crc32(inode, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
    uint32_t count = 0;
    if (plan->path_write && is_new) {
        uint64_t parent_offset = (uint64_t)(plan->parent_inode - 1u) * AFS_INODE_SIZE;
        uint64_t parent_block = mounted_inode_start + parent_offset / AFS_BLOCK_SIZE;
        if (plan->parent_inode != 1 && parent_block == inode_block) {
            uint8_t *parent = scratch + parent_offset % AFS_BLOCK_SIZE;
            set64(parent + 48, new_start + needed);
            set32(parent + AFS_CRC_INODE_OFFSET,
                  crc32(parent, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
        }
        stage_block(count++, inode_block, scratch);
        if (plan->parent_inode == 1) {
            stage_block(count++, mounted_root_dir, write_operation.data + needed * AFS_BLOCK_SIZE);
        } else if (parent_block != inode_block) {
            for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
                scratch[i] = cached_inodes[parent_offset / AFS_BLOCK_SIZE * AFS_BLOCK_SIZE + i];
            uint8_t *parent = scratch + parent_offset % AFS_BLOCK_SIZE;
            set64(parent + 48, new_start + needed);
            set32(parent + AFS_CRC_INODE_OFFSET,
                  crc32(parent, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u));
            stage_block(count++, parent_block, scratch);
        }
        return stage_allocation_metadata(count, count_out, true);
    }
    stage_block(count++, inode_block, scratch);
    if (plan->path_write) return stage_allocation_metadata(count, count_out, true);

    if (is_new) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = cached_directory[i];
        for (uint32_t i = 0; i < 64; ++i) scratch[entry_offset + i] = 0;
        set32(scratch + entry_offset, inode_id);
        scratch[entry_offset + 4u] = 1;
        scratch[entry_offset + 5u] = (uint8_t)name_length;
        for (uint32_t i = 0; i < name_length; ++i) scratch[entry_offset + 8u + i] = (uint8_t)name[i];
        set32(scratch + 8, entry_count + 1u);
        set32(scratch + AFS_CRC_DIR_OFFSET, 0);
        set32(scratch + AFS_CRC_DIR_OFFSET,
              crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
        stage_block(count++, mounted_root_dir, scratch);
    }

    return stage_allocation_metadata(count, count_out, false);
}

static void publish_metadata(uint32_t count) {
    uint64_t inode_blocks = (mounted_inode_count * AFS_INODE_SIZE +
                             AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE;
    for (uint32_t index = 0; index < count; ++index) {
        uint64_t target = journal_targets[index];
        uint8_t *destination = 0;
        if (target == mounted_root_dir) destination = cached_directory;
        else if (target >= mounted_inode_start && target < mounted_inode_start + inode_blocks)
            destination = cached_inodes + (target - mounted_inode_start) * AFS_BLOCK_SIZE;
        if (destination)
            for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
                destination[i] = journal_payloads[index][i];
    }
    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        allocation_bitmap[i] = transaction_bitmap[i];
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
        superblock[i] = journal_payloads[count - 2u][i];
    mounted_hierarchical = (get64(superblock + 96) & 2u) != 0;
}

static bool finish_write(const struct afs_write_plan *plan) {
    uint32_t count;
    if (!stage_metadata(plan, &count) || !commit_metadata(count)) return false;
    publish_metadata(count);
    return true;
}

/* Return errno-compatible failures before touching the journal. */
static int prepare_rename(const char *source, const char *destination,
                          struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported()) return -5;
    if (!source || !destination) return -22;
    uint32_t lengths[2] = {0, 0};
    const char *names[2] = {source, destination};
    for (unsigned n = 0; n < 2; ++n) {
        while (lengths[n] <= 56u && names[n][lengths[n]]) {
            if (names[n][lengths[n]] == '/') return -22;
            ++lengths[n];
        }
        if (!lengths[n] || lengths[n] > 56u ||
            (lengths[n] == 1 && names[n][0] == '.') ||
            (lengths[n] == 2 && names[n][0] == '.' && names[n][1] == '.')) return -22;
    }
    if (!bytes_equal(cached_directory, directory_magic, sizeof(directory_magic)) ||
        crc32(cached_directory, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u) !=
            get32(cached_directory + AFS_CRC_DIR_OFFSET)) return -5;
    uint32_t count = get32(cached_directory + 8), source_offset = 0;
    if (count < 2 || count > 63) return -5;
    bool destination_exists = false;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        uint32_t length = cached_directory[at + 5u];
        if (length == lengths[0] &&
            bytes_equal(cached_directory + at + 8u, (const uint8_t *)source, length))
            source_offset = at;
        if (length == lengths[1] &&
            bytes_equal(cached_directory + at + 8u, (const uint8_t *)destination, length))
            destination_exists = true;
    }
    if (!source_offset) return -2;
    if (destination_exists) return -17;
    uint64_t size, start, blocks;
    if (!load_file_inode(get32(cached_directory + source_offset), &size, &start, &blocks)) return -5;
    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        transaction_bitmap[i] = allocation_bitmap[i];
    plan->size = plan->needed = plan->new_start = 0;
    plan->entry_offset = source_offset;
    plan->name_length = lengths[1];
    plan->is_new = false;
    plan->rename = true;
    plan->deletion = false;
    plan->mkdir = false;
    plan->path_mutation = false;
    for (uint32_t i = 0; i <= lengths[1]; ++i) plan->name[i] = destination[i];
    return 0;
}

int aether_afs_file_rename(const char *source, const char *destination) {
    struct afs_write_plan plan;
    if (write_operation.owner) return -5;
    int result = prepare_rename(source, destination, &plan);
    if (result) return result;
    return finish_write(&plan) ? 0 : -5;
}

static int prepare_delete(const char *name, struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported()) return -5;
    if (!name) return -22;
    uint32_t length = 0;
    while (length <= 56u && name[length]) {
        if (name[length] == '/') return -22;
        ++length;
    }
    if (!length || length > 56u || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.')) return -22;
    if (!bytes_equal(cached_directory, directory_magic, sizeof(directory_magic)) ||
        crc32(cached_directory, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u) !=
            get32(cached_directory + AFS_CRC_DIR_OFFSET)) return -5;
    uint32_t count = get32(cached_directory + 8);
    if (count < 2 || count > 63) return -5;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        if (cached_directory[at + 5u] != length ||
            !bytes_equal(cached_directory + at + 8u, (const uint8_t *)name, length)) continue;
        uint32_t inode_id = get32(cached_directory + at);
        uint64_t size, start, blocks;
        if (!load_file_inode(inode_id, &size, &start, &blocks)) return -5;
        for (uint64_t b = 0; b < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++b)
            transaction_bitmap[b] = allocation_bitmap[b];
        for (uint64_t b = 0; b < blocks; ++b) set_bit(transaction_bitmap, start + b, false);
        plan->size = plan->needed = plan->new_start = 0;
        plan->entry_offset = at;
        plan->entry_count = count;
        plan->inode_id = inode_id;
        plan->is_new = plan->rename = false;
        plan->deletion = true;
        plan->mkdir = false;
        plan->path_mutation = false;
        return 0;
    }
    return -2;
}

int aether_afs_file_delete(const char *name) {
    struct afs_write_plan plan;
    if (write_operation.owner) return -5;
    int result = prepare_delete(name, &plan);
    if (result) return result;
    return finish_write(&plan) ? 0 : -5;
}


static int prepare_mkdir(const char *path, struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported()) return -5;
    if (!path || !*path) return -22;
    const char *cursor = path, *name, *parent_end = 0;
    if (*cursor == '/') ++cursor;
    uint32_t depth = 0, name_length = 0;
    for (;;) {
        name = cursor;
        name_length = 0;
        while (*cursor && *cursor != '/') {
            if (++name_length > 56u) return -22;
            ++cursor;
        }
        if (!name_length || (name_length == 1 && name[0] == '.') ||
            (name_length == 2 && name[0] == '.' && name[1] == '.') ||
            ++depth > AFS_MAX_PATH_DEPTH) return -22;
        if (!*cursor) break;
        parent_end = cursor++;
    }
    char parent_path[AFS_MAX_PATH_DEPTH * 57u + 1u];
    if (!parent_end || parent_end == path) {
        parent_path[0] = '/'; parent_path[1] = 0;
    } else {
        uint32_t n = (uint32_t)(parent_end - path);
        if (n >= sizeof(parent_path)) return -22;
        for (uint32_t i = 0; i < n; ++i) parent_path[i] = path[i];
        parent_path[n] = 0;
    }
    uint32_t parent_id;
    uint64_t parent_block;
    int result = resolve_path(parent_path, true, &parent_id, &parent_block);
    if (result) return result;
    uint32_t count = get32(path_directory + 8);
    if (count >= 63u) return -28;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        if (path_directory[at + 5u] == name_length &&
            bytes_equal(path_directory + at + 8u, (const uint8_t *)name, name_length))
            return -17;
    }
    uint32_t inode_id = 0;
    for (uint32_t id = 2; id <= mounted_inode_count; ++id)
        if (get32(cached_inodes + (uint64_t)(id - 1u) * AFS_INODE_SIZE) == 0) {
            inode_id = id; break;
        }
    if (!inode_id) return -28;
    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        transaction_bitmap[i] = allocation_bitmap[i];
    uint64_t needed = parent_id == 1 ? 1u : 2u, start = 0;
    for (uint64_t b = mounted_file_data_start; b <= mounted_backup - needed; ++b) {
        uint64_t n = 0;
        while (n < needed && !bit_is_set(transaction_bitmap, b + n)) ++n;
        if (n == needed) { start = b; break; }
        b += n;
    }
    if (!start) return -28;
    for (uint64_t b = 0; b < needed; ++b) set_bit(transaction_bitmap, start + b, true);
    if (parent_id != 1) set_bit(transaction_bitmap, parent_block, false);

    uint8_t *child = write_operation.data;
    uint8_t *parent = write_operation.data + AFS_BLOCK_SIZE;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) {
        child[i] = 0;
        parent[i] = path_directory[i];
    }
    child[0] = 'A'; child[1] = 'D'; child[2] = 'I'; child[3] = 'R';
    child[4] = 1; child[6] = 64; set32(child + 8, 2);
    set32(child + 64, inode_id); child[68] = 2; child[69] = 1; child[72] = '.';
    set32(child + 128, parent_id); child[132] = 2; child[133] = 2;
    child[136] = '.'; child[137] = '.';
    set32(child + AFS_CRC_DIR_OFFSET,
          crc32(child, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
    uint32_t at = 64u + count * 64u;
    for (uint32_t i = 0; i < 64u; ++i) parent[at + i] = 0;
    set32(parent + at, inode_id); parent[at + 4u] = 2;
    parent[at + 5u] = (uint8_t)name_length;
    for (uint32_t i = 0; i < name_length; ++i) parent[at + 8u + i] = (uint8_t)name[i];
    set32(parent + 8, count + 1u);
    set32(parent + AFS_CRC_DIR_OFFSET,
          crc32(parent, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
    plan->size = needed * AFS_BLOCK_SIZE;
    plan->needed = needed;
    plan->new_start = start;
    plan->inode_id = inode_id;
    plan->parent_inode = parent_id;
    plan->is_new = true;
    plan->rename = plan->deletion = false;
    plan->mkdir = true;
    plan->path_mutation = false;
    return 0;
}

int aether_afs_path_mkdir(const char *path) {
    struct afs_write_plan plan;
    if (write_operation.owner) return -5;
    int result = prepare_mkdir(path, &plan);
    if (result) return result;
    for (uint64_t i = 0; i < plan.needed; ++i)
        if (!write_fs_block(plan.new_start + i, write_operation.data + i * AFS_BLOCK_SIZE))
            return -5;
    return aether_block_flush() && finish_write(&plan) ? 0 : -5;
}

int aether_afs_mkdir_begin(uint64_t owner, const char *path) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner) return -5;
    int result = prepare_mkdir(path, &write_operation.plan);
    if (result) return result;
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return 0;
}

/* New nested entries use a copy of the parent directory. Its inode and the
   allocation bitmap are published together with the file inode. */
static int prepare_path_write(const char *path, const void *data, uint64_t size,
                              struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported()) return -5;
    if (!path || !*path || (!data && size)) return -22;
    if (size > AFS_ASYNC_WRITE_MAX) return -7;
    const char *cursor = path, *name, *parent_end = 0;
    if (*cursor == '/') ++cursor;
    uint32_t depth = 0, length;
    for (;;) {
        name = cursor;
        length = 0;
        while (*cursor && *cursor != '/') {
            if (++length > 56u) return -22;
            ++cursor;
        }
        if (!length || (length == 1 && name[0] == '.') ||
            (length == 2 && name[0] == '.' && name[1] == '.') ||
            ++depth > AFS_MAX_PATH_DEPTH) return -22;
        if (!*cursor) break;
        parent_end = cursor++;
    }
    char parent_path[AFS_MAX_PATH_DEPTH * 57u + 1u];
    if (!parent_end || parent_end == path) {
        parent_path[0] = '/'; parent_path[1] = 0;
    } else {
        uint32_t n = (uint32_t)(parent_end - path);
        if (n >= sizeof(parent_path)) return -22;
        for (uint32_t i = 0; i < n; ++i) parent_path[i] = path[i];
        parent_path[n] = 0;
    }
    uint32_t parent_id, inode_id = 0;
    uint64_t parent_block, old_start = 0, old_blocks = 0, old_size;
    int result = resolve_path(parent_path, true, &parent_id, &parent_block);
    if (result) return result;
    uint32_t count = get32(path_directory + 8);
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        if (path_directory[at + 5u] == length &&
            bytes_equal(path_directory + at + 8u, (const uint8_t *)name, length)) {
            if (path_directory[at + 4u] != 1) return -21;
            inode_id = get32(path_directory + at);
            if (!load_file_inode(inode_id, &old_size, &old_start, &old_blocks)) return -5;
            break;
        }
    }
    bool is_new = !inode_id;
    if (is_new) {
        if (count >= 63u) return -28;
        for (uint32_t id = 2; id <= mounted_inode_count; ++id)
            if (get32(cached_inodes + (uint64_t)(id - 1u) * AFS_INODE_SIZE) == 0) {
                inode_id = id; break;
            }
        if (!inode_id) return -28;
    }
    uint64_t blocks = (size + AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE;
    uint64_t allocated = blocks + (is_new && parent_id != 1 ? 1u : 0u), start = 0;
    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        transaction_bitmap[i] = allocation_bitmap[i];
    if (allocated) {
        if (allocated > mounted_backup - mounted_file_data_start) return -28;
        for (uint64_t b = mounted_file_data_start; b <= mounted_backup - allocated; ++b) {
            uint64_t n = 0;
            while (n < allocated && !bit_is_set(transaction_bitmap, b + n)) ++n;
            if (n == allocated) { start = b; break; }
            b += n;
        }
        if (!start) return -28;
        for (uint64_t i = 0; i < allocated; ++i) set_bit(transaction_bitmap, start + i, true);
    }
    for (uint64_t i = 0; i < old_blocks; ++i) set_bit(transaction_bitmap, old_start + i, false);
    if (is_new && parent_id != 1) set_bit(transaction_bitmap, parent_block, false);
    for (uint64_t i = 0; i < blocks * AFS_BLOCK_SIZE; ++i)
        write_operation.data[i] = i < size ? ((const uint8_t *)data)[i] : 0;
    if (is_new) {
        uint8_t *parent = write_operation.data + blocks * AFS_BLOCK_SIZE;
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) parent[i] = path_directory[i];
        uint32_t at = 64u + count * 64u;
        for (uint32_t i = 0; i < 64u; ++i) parent[at + i] = 0;
        set32(parent + at, inode_id); parent[at + 4u] = 1; parent[at + 5u] = (uint8_t)length;
        for (uint32_t i = 0; i < length; ++i) parent[at + 8u + i] = (uint8_t)name[i];
        set32(parent + 8, count + 1u);
        set32(parent + AFS_CRC_DIR_OFFSET,
              crc32(parent, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
    }
    plan->size = allocated * AFS_BLOCK_SIZE;
    plan->file_size = size; plan->needed = blocks; plan->new_start = start;
    plan->inode_id = inode_id; plan->parent_inode = parent_id;
    plan->is_new = is_new; plan->path_write = true;
    plan->path_mutation = false;
    plan->rename = plan->deletion = plan->mkdir = false;
    return 0;
}

int aether_afs_path_write_begin(uint64_t owner, const char *path, const void *data, uint64_t size) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner) return -5;
    int result = prepare_path_write(path, data, size, &write_operation.plan);
    if (result) return result;
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return 0;
}

int aether_afs_path_write(const char *path, const void *data, uint64_t size) {
    struct afs_write_plan plan;
    if (write_operation.owner) return -5;
    int result = prepare_path_write(path, data, size, &plan);
    if (result) return result;
    for (uint64_t i = 0; i < plan.size / AFS_BLOCK_SIZE; ++i)
        if (!write_fs_block(plan.new_start + i, write_operation.data + i * AFS_BLOCK_SIZE))
            return -5;
    return aether_block_flush() && finish_write(&plan) ? 0 : -5;
}

static int path_parent(const char *path, uint32_t *id, uint64_t *block,
                       const char **name, uint32_t *length) {
    if (!path || !*path) return -22;
    const char *cursor = path, *separator = 0;
    if (*cursor == '/') ++cursor;
    uint32_t depth = 0;
    for (;;) {
        *name = cursor;
        *length = 0;
        while (*cursor && *cursor != '/') {
            if (++*length > 56u) return -22;
            ++cursor;
        }
        if (!*length || (*length == 1 && (*name)[0] == '.') ||
            (*length == 2 && (*name)[0] == '.' && (*name)[1] == '.') ||
            ++depth > AFS_MAX_PATH_DEPTH) return -22;
        if (!*cursor) break;
        separator = cursor++;
    }
    char parent[AFS_MAX_PATH_DEPTH * 57u + 1u];
    if (!separator || separator == path) { parent[0] = '/'; parent[1] = 0; }
    else {
        uint32_t n = (uint32_t)(separator - path);
        if (n >= sizeof(parent)) return -22;
        for (uint32_t i = 0; i < n; ++i) parent[i] = path[i];
        parent[n] = 0;
    }
    return resolve_path(parent, true, id, block);
}

static int directory_entry(const uint8_t *directory, const char *name, uint32_t length) {
    uint32_t count = get32(directory + 8);
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        if (directory[at + 5u] == length &&
            bytes_equal(directory + at + 8u, (const uint8_t *)name, length)) return (int)at;
    }
    return -1;
}

static void seal_directory(uint8_t *directory) {
    set32(directory + AFS_CRC_DIR_OFFSET,
          crc32(directory, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u));
}

/* Check the entire subtree before changing its parent. This rejects cycles,
   duplicate inodes and moves that would exceed the path depth limit. */
static int validate_directory_move(uint32_t id, uint32_t parent, uint64_t block,
                                   uint32_t destination_parent, uint32_t new_depth) {
    if (id == destination_parent) return -22;
    for (uint32_t i = 0; i < sizeof(directory_seen); ++i) directory_seen[i] = 0;
    directory_seen[(id - 1u) / 8u] |= (uint8_t)(1u << ((id - 1u) & 7u));
    uint32_t pending = 1;
    directory_walk[0].id = id; directory_walk[0].parent = parent;
    directory_walk[0].block = block; directory_walk[0].depth = new_depth;
    while (pending) {
        --pending;
        uint32_t current = directory_walk[pending].id;
        uint32_t current_parent = directory_walk[pending].parent;
        uint32_t depth = directory_walk[pending].depth;
        uint64_t current_block = directory_walk[pending].block;
        if (!read_path_directory(current, current_parent, current_block)) return -5;
        uint32_t count = get32(path_directory + 8);
        for (uint32_t i = 2; i < count; ++i) {
            uint32_t at = 64u + i * 64u, child = get32(path_directory + at);
            if (child == destination_parent) return -22;
            if (depth >= AFS_MAX_PATH_DEPTH) return -22;
            uint32_t index = child - 1u;
            if (directory_seen[index / 8u] & (1u << (index & 7u))) return -5;
            directory_seen[index / 8u] |= (uint8_t)(1u << (index & 7u));
            uint64_t child_block, size, blocks;
            if (path_directory[at + 4u] == 2) {
                if (pending >= AFS_MAX_INODES || !load_directory_inode(child, &child_block))
                    return -5;
                directory_walk[pending].id = child;
                directory_walk[pending].parent = current;
                directory_walk[pending].block = child_block;
                directory_walk[pending++].depth = depth + 1u;
            } else if (!load_file_inode(child, &size, &child_block, &blocks)) return -5;
        }
    }
    return 0;
}

static int prepare_path_mutation(const char *source, const char *destination,
                                 struct afs_write_plan *plan) {
    if (!mounted || !mounted_journaled || !aether_block_flush_supported()) return -5;
    uint32_t parent, second = 0, length, dest_length = 0;
    uint64_t block, dest_block = 0;
    const char *name, *dest_name = 0;
    int result = path_parent(source, &parent, &block, &name, &length);
    if (result) return result;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) mutation_directories[0][i] = path_directory[i];
    int entry = directory_entry(mutation_directories[0], name, length);
    if (entry < 0) return -2;
    uint32_t inode = get32(mutation_directories[0] + entry);
    uint8_t kind = mutation_directories[0][entry + 4u];
    uint64_t extent, blocks, size;
    if (kind == 2) {
        if (!load_directory_inode(inode, &extent) ||
            !read_path_directory(inode, parent, extent)) return -5;
        if (!destination && get32(path_directory + 8) != 2) return -39;
        blocks = 1;
    } else if (!load_file_inode(inode, &size, &extent, &blocks)) return -5;

    bool move_directory = false;
    if (destination) {
        result = path_parent(destination, &second, &dest_block, &dest_name, &dest_length);
        if (result) return result;
        if (directory_entry(path_directory, dest_name, dest_length) >= 0) return -17;
        if (second != parent) {
            if (get32(path_directory + 8) >= 63u) return -28;
            for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
                mutation_directories[1][i] = path_directory[i];
            if (kind == 2) {
                uint32_t depth = 1;
                const char *cursor = destination + (*destination == '/' ? 1 : 0);
                for (; *cursor; ++cursor) if (*cursor == '/') ++depth;
                result = validate_directory_move(inode, parent, extent, second, depth);
                if (result) return result;
                if (!read_path_directory(inode, parent, extent)) return -5;
                for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
                    mutation_directories[2][i] = path_directory[i];
                set32(mutation_directories[2] + 128, second);
                seal_directory(mutation_directories[2]);
                move_directory = true;
            }
        }
    }
    uint8_t *from = mutation_directories[0];
    if (destination && second == parent) {
        from[entry + 5] = (uint8_t)dest_length;
        for (uint32_t i = 0; i < 56u; ++i)
            from[entry + 8u + i] = i < dest_length ? (uint8_t)dest_name[i] : 0;
        second = 0;
    } else {
        uint32_t count = get32(from + 8);
        uint32_t last = 64u + (count - 1u) * 64u;
        for (uint32_t i = (uint32_t)entry; i < last; ++i) from[i] = from[i + 64u];
        for (uint32_t i = 0; i < 64u; ++i) from[last + i] = 0;
        set32(from + 8, count - 1u);
        if (destination) {
            uint8_t *to = mutation_directories[1];
            uint32_t n = get32(to + 8), at = 64u + n * 64u;
            for (uint32_t i = 0; i < 64u; ++i) to[at + i] = 0;
            set32(to + at, inode); to[at + 4u] = kind; to[at + 5u] = (uint8_t)dest_length;
            for (uint32_t i = 0; i < dest_length; ++i) to[at + 8u + i] = (uint8_t)dest_name[i];
            set32(to + 8, n + 1u);
        }
    }
    seal_directory(from);
    if (second) seal_directory(mutation_directories[1]);
    for (uint64_t i = 0; i < mounted_bitmap_blocks * AFS_BLOCK_SIZE; ++i)
        transaction_bitmap[i] = allocation_bitmap[i];
    uint64_t needed = (parent != 1 ? 1u : 0u) + (second && second != 1 ? 1u : 0u) +
                      (move_directory ? 1u : 0u), start = 0;
    if (needed) {
        for (uint64_t b = mounted_file_data_start; b <= mounted_backup - needed; ++b) {
            uint64_t n = 0;
            while (n < needed && !bit_is_set(transaction_bitmap, b + n)) ++n;
            if (n == needed) { start = b; break; }
            b += n;
        }
        if (!start) return -28;
        for (uint64_t i = 0; i < needed; ++i) set_bit(transaction_bitmap, start + i, true);
    }
    if (parent != 1) set_bit(transaction_bitmap, block, false);
    if (second && second != 1) set_bit(transaction_bitmap, dest_block, false);
    if (move_directory) set_bit(transaction_bitmap, extent, false);
    if (!destination)
        for (uint64_t i = 0; i < blocks; ++i) set_bit(transaction_bitmap, extent + i, false);
    uint32_t written = 0;
    if (parent != 1) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            write_operation.data[written * AFS_BLOCK_SIZE + i] = mutation_directories[0][i];
        ++written;
    }
    if (second && second != 1) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            write_operation.data[written * AFS_BLOCK_SIZE + i] = mutation_directories[1][i];
        ++written;
    }
    if (move_directory) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            write_operation.data[written * AFS_BLOCK_SIZE + i] = mutation_directories[2][i];
    }
    plan->size = needed * AFS_BLOCK_SIZE; plan->new_start = start;
    plan->inode_id = inode; plan->parent_inode = parent; plan->second_parent = second;
    plan->moved_directory = move_directory ? inode : 0;
    plan->path_mutation = true; plan->deletion = !destination;
    plan->mkdir = plan->rename = plan->path_write = false;
    return 0;
}

int aether_afs_path_mutation_begin(uint64_t owner, const char *source, const char *destination) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner) return -5;
    int result = prepare_path_mutation(source, destination, &write_operation.plan);
    if (result) return result;
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return 0;
}

int aether_afs_path_mutation(const char *source, const char *destination) {
    struct afs_write_plan plan;
    if (write_operation.owner) return -5;
    int result = prepare_path_mutation(source, destination, &plan);
    if (result) return result;
    for (uint64_t i = 0; i < plan.size / AFS_BLOCK_SIZE; ++i)
        if (!write_fs_block(plan.new_start + i, write_operation.data + i * AFS_BLOCK_SIZE))
            return -5;
    return aether_block_flush() && finish_write(&plan) ? 0 : -5;
}

bool aether_afs_file_write(const char *name, const void *data, uint64_t size) {
    struct afs_write_plan plan;
    if (write_operation.owner || !prepare_write(name, data, size, &plan)) return false;
    const uint8_t *source = (const uint8_t *)data;
    uint64_t copied = 0;
    for (uint64_t index = 0; index < plan.needed; ++index) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = 0;
        uint32_t chunk = (uint32_t)((size - copied) < AFS_BLOCK_SIZE ?
                                    size - copied : AFS_BLOCK_SIZE);
        for (uint32_t i = 0; i < chunk; ++i) scratch[i] = source[copied + i];
        if (!write_fs_block(plan.new_start + index, scratch)) return false;
        copied += chunk;
    }
    return aether_block_flush() && finish_write(&plan);
}

bool aether_afs_write_busy(void) { return write_operation.owner != 0; }
bool aether_afs_write_owned(uint64_t owner) {
    return owner && write_operation.owner == owner;
}

bool aether_afs_write_begin(uint64_t owner, const char *name, const void *data, uint64_t size) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner ||
        size > AFS_ASYNC_WRITE_MAX ||
        !prepare_write(name, data, size, &write_operation.plan)) return false;
    for (uint64_t i = 0; i < size; ++i)
        write_operation.data[i] = ((const uint8_t *)data)[i];
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return true;
}

int aether_afs_rename_begin(uint64_t owner, const char *source, const char *destination) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner) return -5;
    int result = prepare_rename(source, destination, &write_operation.plan);
    if (result) return result;
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return 0;
}

int aether_afs_delete_begin(uint64_t owner, const char *name) {
    if (!owner || owner == AFS_RECOVERY_OWNER || write_operation.owner) return -5;
    int result = prepare_delete(name, &write_operation.plan);
    if (result) return result;
    write_operation.owner = owner;
    write_operation.progress = 0;
    write_operation.chunk = write_operation.count = write_operation.index = 0;
    write_operation.phase = WRITE_DATA;
    write_operation.submitted = write_operation.journal_started = write_operation.detached = false;
    return 0;
}

static void abort_write(uint64_t owner) {
    aether_block_async_cancel(owner);
    if (write_operation.journal_started) {
        /* A prepared header may have reached disk. Replay the journal before
           accepting another operation, even if the device reported failure. */
        mounted = false;
        recovery_needed = true;
    }
    write_operation.owner = 0;
    write_operation.detached = false;
}

void aether_afs_write_cancel(uint64_t owner) {
    if (!aether_afs_write_owned(owner) || write_operation.detached) return;
    if (write_operation.journal_started &&
        aether_block_async_reassign(owner, AFS_RECOVERY_OWNER)) {
        /* Once publication starts, finish it independently of the caller.
           The timer drives the transaction until completion or an I/O error. */
        write_operation.owner = AFS_RECOVERY_OWNER;
        write_operation.detached = true;
        write_operation.deadline = 0;
        return;
    }
    abort_write(owner);
}

static void advance_write(void) {
    switch (write_operation.phase) {
    case WRITE_DATA:
        write_operation.progress += write_operation.chunk;
        if (write_operation.progress == write_operation.plan.size)
            write_operation.phase = WRITE_DATA_FLUSH;
        break;
    case WRITE_DATA_FLUSH:
        write_operation.phase = WRITE_JOURNAL;
        write_operation.index = 0;
        break;
    case WRITE_JOURNAL:
        if (++write_operation.index == write_operation.count) {
            write_operation.index = 0;
            write_operation.phase = WRITE_JOURNAL_FLUSH;
        }
        break;
    case WRITE_JOURNAL_FLUSH: write_operation.phase = WRITE_PREPARE; break;
    case WRITE_PREPARE: write_operation.phase = WRITE_PREPARE_FLUSH; break;
    case WRITE_PREPARE_FLUSH:
        write_operation.phase = WRITE_TARGET;
        write_operation.index = 0;
        break;
    case WRITE_TARGET:
        if (++write_operation.index == write_operation.count) {
            write_operation.index = 0;
            write_operation.phase = WRITE_TARGET_FLUSH;
        }
        break;
    case WRITE_TARGET_FLUSH: write_operation.phase = WRITE_CLEAR_OTHER; break;
    case WRITE_CLEAR_OTHER: write_operation.phase = WRITE_CLEAR_OTHER_FLUSH; break;
    case WRITE_CLEAR_OTHER_FLUSH: write_operation.phase = WRITE_CLEAR_SLOT; break;
    case WRITE_CLEAR_SLOT: write_operation.phase = WRITE_CLEAR_SLOT_FLUSH; break;
    case WRITE_CLEAR_SLOT_FLUSH: break;
    }
}

/* Submit one request per step. Journal barriers have the same ordering as
   commit_metadata: payloads, prepared header, targets, then both clean headers. */
int aether_afs_write_step(uint64_t owner) {
    if (!aether_afs_write_owned(owner)) return -1;
    if (write_operation.submitted) {
        int result = aether_block_async_finish(owner);
        if (result == 0) return 0;
        if (result < 0) goto failed;
#if AETHER_TEST_JOURNAL_FAIL != 0
        /* Simulate an uncertain completion after the device has performed
           the selected operation. Inject only once per boot. */
        static bool injected;
        if (!injected && (unsigned)write_operation.phase + 1u == AETHER_TEST_JOURNAL_FAIL &&
            write_operation.index == 0) {
            injected = true;
            goto failed;
        }
#endif
        write_operation.submitted = false;
        if (write_operation.phase == WRITE_CLEAR_SLOT_FLUSH) {
            journal_sequence = write_operation.sequence;
            publish_metadata(write_operation.count);
            write_operation.owner = 0;
            return 1;
        }
        if (write_operation.phase == WRITE_DATA_FLUSH) {
            if (!stage_metadata(&write_operation.plan, &write_operation.count)) goto failed;
            write_operation.sequence = journal_sequence + 1u;
        }
        advance_write();
    }
    uint64_t block = 0;
    const uint8_t *payload = write_operation.block;
    bool flush = false;
    switch (write_operation.phase) {
    case WRITE_DATA: {
        uint64_t left = write_operation.plan.size - write_operation.progress;
        if (!left) {
            write_operation.phase = WRITE_DATA_FLUSH;
            flush = true;
            break;
        }
        write_operation.chunk = left < AFS_BLOCK_SIZE ? (uint32_t)left : AFS_BLOCK_SIZE;
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            write_operation.block[i] = i < write_operation.chunk ?
                write_operation.data[write_operation.progress + i] : 0;
        block = write_operation.plan.new_start + write_operation.progress / AFS_BLOCK_SIZE;
        break;
    }
    case WRITE_DATA_FLUSH:
    case WRITE_JOURNAL_FLUSH:
    case WRITE_PREPARE_FLUSH:
    case WRITE_TARGET_FLUSH:
    case WRITE_CLEAR_OTHER_FLUSH:
    case WRITE_CLEAR_SLOT_FLUSH:
        flush = true;
        break;
    case WRITE_JOURNAL:
        block = mounted_journal_start + 2u + write_operation.index;
        payload = journal_payloads[write_operation.index];
        break;
    case WRITE_PREPARE:
        block = mounted_journal_start + (write_operation.sequence & 1u);
        journal_header(write_operation.block, 1, write_operation.count, write_operation.sequence);
        write_operation.journal_started = true;
        break;
    case WRITE_TARGET:
        block = journal_targets[write_operation.index];
        payload = journal_payloads[write_operation.index];
        break;
    case WRITE_CLEAR_OTHER:
    case WRITE_CLEAR_SLOT:
        block = mounted_journal_start + ((write_operation.sequence & 1u) ^
                                          (write_operation.phase == WRITE_CLEAR_OTHER ? 1u : 0u));
        journal_header(write_operation.block, 0, 0, write_operation.sequence);
        break;
    }
    int result = flush ? aether_block_async_flush(owner) :
        aether_block_async_write(owner, block * AFS_SECTORS_PER_BLOCK,
                                      payload, AFS_SECTORS_PER_BLOCK);
    if (result < 0) goto failed;
    write_operation.submitted = result > 0;
#if AETHER_TEST_JOURNAL_HOLD != 0
    if (result > 0 && (unsigned)write_operation.phase + 1u == AETHER_TEST_JOURNAL_HOLD &&
        write_operation.index == 0)
        aether_virtio_blk_test_hold(200);
#endif
    return 0;
failed:
    abort_write(owner);
    return -1;
}

void aether_afs_write_pump(uint64_t ticks) {
    if (!write_operation.detached || write_operation.owner != AFS_RECOVERY_OWNER) return;
    if (!write_operation.deadline) write_operation.deadline = ticks + 1000u;
    if ((int64_t)(ticks - write_operation.deadline) >= 0) {
        abort_write(AFS_RECOVERY_OWNER);
        write_operation.detached = false;
        return;
    }
    if (!aether_block_async_available(AFS_RECOVERY_OWNER)) return;
    int result = aether_afs_write_step(AFS_RECOVERY_OWNER);
    write_operation.deadline = ticks + 1000u;
    if (result != 0) write_operation.detached = false;
}

bool aether_afs_recover_if_needed(void) {
    if (!recovery_needed) return true;
    return !write_operation.owner && aether_afs_mount();
}

void aether_afs_device_failed(void) {
    mounted = false;
    recovery_needed = true;
    ++filesystem_generation;
}

static bool recover_journal(void) {
    uint8_t *first = journal_headers[0], *second = journal_headers[1];
    bool first_ok = read_fs_block(mounted_journal_start, first) && journal_header_valid(first);
    bool second_ok = read_fs_block(mounted_journal_start + 1u, second) &&
        journal_header_valid(second);
    if (!mounted_journaled || (!first_ok && !second_ok)) return false;
    uint64_t slot = second_ok && (!first_ok || get64(second + 16) > get64(first + 16) ||
        (get64(second + 16) == get64(first + 16) &&
         get32(second + 12) == 0u && get32(first + 12) != 0u)) ? 1u : 0u;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = slot ? second[i] : first[i];
    uint32_t state = get32(scratch + 12);
    uint64_t sequence = get64(scratch + 16);
    uint32_t count = get32(scratch + 24);
    if (state == 0) {
        if (count != 0) return false;
        journal_sequence = sequence;
        return true;
    }
    if (state != 1 || count == 0 || count > 38u ||
        !aether_block_flush_supported()) return false;
    for (uint32_t index = 0; index < count; ++index) {
        uint64_t target = get64(scratch + 32u + index * 8u);
        if (!metadata_target(target)) return false;
        for (uint32_t previous = 0; previous < index; ++previous)
            if (target == journal_targets[previous]) return false;
        journal_targets[index] = target;
    }
    for (uint32_t index = 0; index < count; ++index) {
        if (!read_fs_block(mounted_journal_start + 2u + index, journal_payloads[index]) ||
            crc32(journal_payloads[index], AFS_BLOCK_SIZE, UINT32_MAX, UINT32_MAX) !=
                get32(scratch + 344u + index * 4u)) return false;
    }
    for (uint32_t index = 0; index < count; ++index)
        if (!write_fs_block(journal_targets[index], journal_payloads[index])) return false;
    if (!aether_block_flush()) return false;
    journal_sequence = sequence;
    journal_header(scratch, 0, 0, journal_sequence);
    if (!write_fs_block(mounted_journal_start + (slot ^ 1u), scratch) ||
        !aether_block_flush()) return false;
    return write_fs_block(mounted_journal_start + slot, scratch) &&
        aether_block_flush();
}

static bool validate_bitmap(uint64_t total, uint64_t bitmap_start,
                            uint64_t bitmap_blocks, uint64_t inode_start,
                            uint64_t inode_blocks, uint64_t root_dir,
                            uint64_t journal_start, uint64_t journal_blocks,
                            uint64_t backup, uint32_t expected_crc) {
    uint32_t crc = UINT32_MAX;
    uint64_t bit_index = 0;
    for (uint64_t block = 0; block < bitmap_blocks; ++block) {
        if (!read_fs_block(bitmap_start + block, scratch)) return false;
        crc = crc_update(crc, scratch, AFS_BLOCK_SIZE, UINT32_MAX, UINT32_MAX);
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i)
            allocation_bitmap[block * AFS_BLOCK_SIZE + i] = scratch[i];
        for (uint32_t byte = 0; byte < AFS_BLOCK_SIZE; ++byte) {
            uint8_t value = scratch[byte];
            for (uint32_t bit = 0; bit < 8; ++bit, ++bit_index) {
                bool allocated = (value & (1u << bit)) != 0;
                bool must_be_allocated = bit_index >= total || bit_index == 0 ||
                    (bit_index >= bitmap_start && bit_index < bitmap_start + bitmap_blocks) ||
                    (bit_index >= inode_start && bit_index < inode_start + inode_blocks) ||
                    bit_index == root_dir ||
                    (bit_index >= journal_start && bit_index < journal_start + journal_blocks) ||
                    bit_index == backup;
                if (must_be_allocated && !allocated) return false;
            }
        }
    }
    return ~crc == expected_crc;
}

bool aether_afs_mount(void) {
    ++filesystem_generation;
    mounted = false;
    mounted_blocks = 0;
    mounted_bitmap_blocks = 0;
    /* A new mount revalidates the journal after a device reset. Never retry
       an interrupted filesystem write in place. */
    if (!aether_block_sector_count() && !aether_block_recover())
        return false;
    uint64_t device_sectors = aether_block_sector_count();
    if (device_sectors < 256u * AFS_SECTORS_PER_BLOCK ||
        device_sectors % AFS_SECTORS_PER_BLOCK != 0) return false;
    mounted_blocks = device_sectors / AFS_SECTORS_PER_BLOCK;
    bool damaged_primary = !read_fs_block(0, superblock) ||
        !bytes_equal(superblock, super_magic, sizeof(super_magic)) ||
        crc32(superblock, AFS_BLOCK_SIZE, AFS_CRC_SUPER_OFFSET,
              AFS_CRC_SUPER_OFFSET + 4u) != get32(superblock + AFS_CRC_SUPER_OFFSET);
    /* A prepared transaction can tear the primary superblock. The backup
       supplies the layout needed to find and replay that transaction. */
    if (damaged_primary && !read_fs_block(mounted_blocks - 1u, superblock)) goto fail;
    if (!bytes_equal(superblock, super_magic, sizeof(super_magic)) ||
        get16(superblock + 8) != 1 || get16(superblock + 10) != 128 ||
        get32(superblock + 12) != AFS_BLOCK_SIZE ||
        (get64(superblock + 96) != 0u && get64(superblock + 96) != 1u &&
         get64(superblock + 96) != 3u) ||
        crc32(superblock, AFS_BLOCK_SIZE, AFS_CRC_SUPER_OFFSET,
              AFS_CRC_SUPER_OFFSET + 4u) != get32(superblock + AFS_CRC_SUPER_OFFSET))
        goto fail;

    uint64_t total = get64(superblock + 16);
    uint64_t bitmap_start = get64(superblock + 24);
    uint64_t bitmap_blocks = get64(superblock + 32);
    uint64_t inode_start = get64(superblock + 40);
    uint64_t inode_blocks = get64(superblock + 48);
    uint64_t data_start = get64(superblock + 56);
    uint64_t backup = get64(superblock + 64);
    uint64_t inode_count = get64(superblock + 72);
    uint64_t root_dir = get64(superblock + 88);
    uint64_t features = get64(superblock + 96);
    uint64_t journal_start = get64(superblock + 112);
    uint64_t journal_blocks = get64(superblock + 120);
    uint64_t expected_journal_start = root_dir + 1u;
    uint64_t expected_file_data_start = expected_journal_start + AFS_JOURNAL_BLOCKS;
    if (((features & 1u) && (journal_start != expected_journal_start ||
                            journal_blocks != AFS_JOURNAL_BLOCKS)) ||
        (features == 0u && (journal_start != 0 || journal_blocks != 0))) goto fail;
    if (total > AFS_MAX_BLOCKS || total * AFS_SECTORS_PER_BLOCK != device_sectors ||
        bitmap_start != 1 || bitmap_blocks != (total + 32767u) / 32768u ||
        bitmap_blocks > AFS_MAX_BITMAP_BLOCKS ||
        inode_start != bitmap_start + bitmap_blocks ||
        inode_count != (total / 8u < 64u ? 64u : (total / 8u > 4096u ? 4096u : total / 8u)) ||
        get32(superblock + 80) != 1 || get32(superblock + 84) != AFS_INODE_SIZE ||
        inode_blocks != (inode_count * AFS_INODE_SIZE + AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE ||
        data_start != inode_start + inode_blocks || root_dir != data_start ||
        backup != total - 1u || root_dir >= backup ||
        ((features & 1u) && expected_file_data_start >= backup)) goto fail;

    mounted_blocks = total;
    mounted_inode_start = inode_start;
    mounted_inode_count = inode_count;
    mounted_data_start = data_start;
    mounted_file_data_start = (features & 1u) ? expected_file_data_start : root_dir + 1u;
    mounted_journal_start = journal_start;
    mounted_journal_blocks = journal_blocks;
    mounted_root_dir = root_dir;
    mounted_backup = backup;
    mounted_bitmap_blocks = bitmap_blocks;
    mounted_journaled = (features & 1u) != 0;
    mounted_hierarchical = (features & 2u) != 0;
    if (damaged_primary) {
        if (!mounted_journaled) goto fail;
        bool prepared = false;
        for (uint64_t slot = 0; slot < 2; ++slot)
            if (read_fs_block(journal_start + slot, scratch) &&
                journal_header_valid(scratch) && get32(scratch + 12) == 1u)
                prepared = true;
        if (!prepared) goto fail;
    }
    if (mounted_journaled && (!recover_journal() || !read_fs_block(0, superblock)))
        goto fail;
    if (damaged_primary &&
        (!bytes_equal(superblock, super_magic, sizeof(super_magic)) ||
         crc32(superblock, AFS_BLOCK_SIZE, AFS_CRC_SUPER_OFFSET,
               AFS_CRC_SUPER_OFFSET + 4u) != get32(superblock + AFS_CRC_SUPER_OFFSET)))
        goto fail;
    if (!read_fs_block(backup, scratch) ||
        !bytes_equal(superblock, scratch, AFS_BLOCK_SIZE) ||
        !validate_bitmap(total, bitmap_start, bitmap_blocks, inode_start,
                         inode_blocks, root_dir, journal_start, journal_blocks,
                         backup, get32(superblock + 108)))
        goto fail;

    if (!read_fs_block(inode_start, scratch) ||
        !bytes_equal(scratch, inode_magic, sizeof(inode_magic)) ||
        crc32(scratch, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET,
              AFS_CRC_INODE_OFFSET + 4u) != get32(scratch + AFS_CRC_INODE_OFFSET) ||
        get16(scratch + 4) != 1 || get16(scratch + 6) != 2 ||
        get32(scratch + 8) != 0 || get32(scratch + 12) != 0755 ||
        get32(scratch + 16) != 0 || get32(scratch + 20) != 0 ||
        get32(scratch + 24) != 2 || get32(scratch + 28) != 1 ||
        get64(scratch + 32) != AFS_BLOCK_SIZE || get64(scratch + 40) != 1 ||
        get64(scratch + 48) != root_dir || get64(scratch + 56) != 1)
        goto fail;

    if (!read_fs_block(root_dir, scratch) ||
        !bytes_equal(scratch, directory_magic, sizeof(directory_magic)) ||
        get16(scratch + 4) != 1 || get16(scratch + 6) != 64 ||
        get32(scratch + 8) < 2 || get32(scratch + 8) > 63 ||
        crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET,
              AFS_CRC_DIR_OFFSET + 4u) != get32(scratch + AFS_CRC_DIR_OFFSET))
        goto fail;
    if (get32(scratch + 64) != 1 || scratch[68] != 2 || scratch[69] != 1 ||
        scratch[72] != '.' || get32(scratch + 128) != 1 ||
        scratch[132] != 2 || scratch[133] != 2 ||
        scratch[136] != '.' || scratch[137] != '.') goto fail;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) cached_directory[i] = scratch[i];
    for (uint64_t block = 0; block < inode_blocks; ++block)
        if (!read_fs_block(inode_start + block, cached_inodes + block * AFS_BLOCK_SIZE))
            goto fail;

    mounted = true;
    recovery_needed = false;
    return true;
fail:
    mounted_blocks = 0;
    mounted_bitmap_blocks = 0;
    return false;
}

bool aether_afs_is_mounted(void) { return mounted; }
uint64_t aether_afs_block_count(void) { return mounted ? mounted_blocks : 0; }

static bool bitmap_block_allocated(uint64_t block) {
    if (block >= mounted_blocks || block / (AFS_BLOCK_SIZE * 8u) >= mounted_bitmap_blocks)
        return false;
    return (allocation_bitmap[block >> 3] & (1u << (block & 7u))) != 0;
}

bool aether_afs_get_space(struct aether_afs_space_info *info) {
    if (!mounted || !info || !mounted_blocks) return false;
    uint64_t allocated = 0;
    uint64_t bitmap_bytes = (mounted_blocks + 7u) / 8u;
    for (uint64_t i = 0; i < bitmap_bytes; ++i) {
        uint8_t bits = allocation_bitmap[i];
        if (i + 1u == bitmap_bytes && (mounted_blocks & 7u))
            bits &= (uint8_t)((1u << (mounted_blocks & 7u)) - 1u);
        while (bits) { allocated += bits & 1u; bits >>= 1; }
    }
    *info = (struct aether_afs_space_info){
        .total_blocks = mounted_blocks,
        .free_blocks = mounted_blocks - allocated,
        .block_size = AFS_BLOCK_SIZE
    };
    return true;
}

static bool load_file_inode(uint32_t inode_id, uint64_t *size_out,
                            uint64_t *extent_start_out, uint64_t *extent_blocks_out) {
    if (!mounted || inode_id < 2 || inode_id > mounted_inode_count ||
        !size_out || !extent_start_out || !extent_blocks_out) return false;
    uint64_t inode_offset = (uint64_t)(inode_id - 1u) * AFS_INODE_SIZE;
    const uint8_t *inode = cached_inodes + inode_offset;
    if (!bytes_equal(inode, inode_magic, sizeof(inode_magic)) ||
        crc32(inode, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET,
              AFS_CRC_INODE_OFFSET + 4u) != get32(inode + AFS_CRC_INODE_OFFSET) ||
        get16(inode + 4) != 1 || get16(inode + 6) != 1 ||
        get32(inode + 8) != 0 || get32(inode + 12) != 0644 ||
        get32(inode + 16) != 0 || get32(inode + 20) != 0 ||
        get32(inode + 24) != 1 || get64(inode + 40) != 1)
        return false;
    uint32_t extent_count = get32(inode + 28);
    uint64_t size = get64(inode + 32);
    uint64_t extent_start = get64(inode + 48);
    uint64_t extent_blocks = get64(inode + 56);
    uint64_t required_blocks = (size + AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE;
    uint64_t maximum_file_size = (mounted_backup - mounted_file_data_start) * AFS_BLOCK_SIZE;
    if (size > maximum_file_size || extent_count != (required_blocks ? 1u : 0u) ||
        extent_blocks != required_blocks) return false;
    if (required_blocks) {
        if (extent_start < mounted_file_data_start || extent_start >= mounted_backup ||
            extent_blocks > mounted_backup - extent_start) return false;
        for (uint64_t index = 0; index < extent_blocks; ++index)
            if (!bitmap_block_allocated(extent_start + index)) return false;
    } else if (extent_start != 0) {
        return false;
    }
    *size_out = size;
    *extent_start_out = extent_start;
    *extent_blocks_out = extent_blocks;
    return true;
}

uint64_t aether_afs_generation(void) { return filesystem_generation; }

bool aether_afs_read_extent(const struct aether_afs_file *file, uint64_t *start,
                             uint64_t *generation) {
    uint64_t size, blocks;
    if (!file || !start || !generation ||
        !load_file_inode(file->inode_id, &size, start, &blocks) || size != file->size)
        return false;
    *generation = filesystem_generation;
    return true;
}

static bool load_directory_inode(uint32_t id, uint64_t *block_out) {
    if (!mounted || !block_out || !id || id > mounted_inode_count) return false;
    if (id == 1) { *block_out = mounted_root_dir; return true; }
    if (!mounted_hierarchical) return false;
    const uint8_t *p = cached_inodes + (uint64_t)(id - 1u) * AFS_INODE_SIZE;
    if (!bytes_equal(p, inode_magic, sizeof(inode_magic)) ||
        crc32(p, AFS_INODE_SIZE, AFS_CRC_INODE_OFFSET, AFS_CRC_INODE_OFFSET + 4u) !=
            get32(p + AFS_CRC_INODE_OFFSET) ||
        get16(p + 4) != 1 || get16(p + 6) != 2 || get32(p + 8) != 0 ||
        get32(p + 12) != 0755 || get32(p + 16) != 0 || get32(p + 20) != 0 ||
        get32(p + 24) != 2 || get32(p + 28) != 1 || get64(p + 32) != AFS_BLOCK_SIZE ||
        get64(p + 40) != 1 || get64(p + 56) != 1) return false;
    uint64_t block = get64(p + 48);
    if (block < mounted_file_data_start || block >= mounted_backup ||
        !bitmap_block_allocated(block)) return false;
    *block_out = block;
    return true;
}

/* The caller holds the filesystem lock and owns the block device slot. */
static bool read_path_directory(uint32_t id, uint32_t parent, uint64_t block) {
    if (id == 1) {
        for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) path_directory[i] = cached_directory[i];
    } else if (!read_fs_block(block, path_directory)) return false;
    const uint8_t *d = path_directory;
    if (!bytes_equal(d, directory_magic, sizeof(directory_magic)) ||
        get16(d + 4) != 1 || get16(d + 6) != 64 ||
        crc32(d, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET, AFS_CRC_DIR_OFFSET + 4u) !=
            get32(d + AFS_CRC_DIR_OFFSET)) return false;
    uint32_t count = get32(d + 8);
    if (count < 2 || count > 63 || get32(d + 64) != id ||
        d[68] != 2 || d[69] != 1 || d[72] != '.' ||
        get32(d + 128) != parent || d[132] != 2 || d[133] != 2 ||
        d[136] != '.' || d[137] != '.') return false;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        uint8_t kind = d[at + 4u], length = d[at + 5u];
        if ((kind != 1 && (kind != 2 || !mounted_hierarchical)) ||
            !length || length > 56 || get32(d + at) < 2 ||
            get32(d + at) > mounted_inode_count ||
            (length == 1 && d[at + 8u] == '.') ||
            (length == 2 && d[at + 8u] == '.' && d[at + 9u] == '.')) return false;
        for (uint32_t j = 0; j < length; ++j)
            if (!d[at + 8u + j] || d[at + 8u + j] == '/') return false;
        for (uint32_t j = 2; j < i; ++j) {
            uint32_t previous = 64u + j * 64u;
            if (get32(d + previous) == get32(d + at) ||
                (d[previous + 5u] == length &&
                 bytes_equal(d + previous + 8u, d + at + 8u, length))) return false;
        }
    }
    return true;
}

static int resolve_path(const char *path, bool directory, uint32_t *id_out, uint64_t *block_out) {
    if (!mounted || !path || !*path) return -22;
    if (*path == '/') ++path;
    uint32_t id = 1, parent = 1, visited[AFS_MAX_PATH_DEPTH + 1u] = {1}, depth = 0;
    uint64_t block = mounted_root_dir;
    while (*path) {
        const char *name = path;
        uint32_t length = 0;
        while (*path && *path != '/') {
            if (++length > 56) return -22;
            ++path;
        }
        if (!length || (length == 1 && name[0] == '.') ||
            (length == 2 && name[0] == '.' && name[1] == '.') ||
            ++depth > AFS_MAX_PATH_DEPTH || (*path == '/' && !path[1])) return -22;
        if (!read_path_directory(id, parent, block)) return -5;
        uint32_t count = get32(path_directory + 8), child = 0;
        uint8_t kind = 0;
        for (uint32_t i = 2; i < count; ++i) {
            uint32_t at = 64u + i * 64u;
            if (path_directory[at + 5u] == length &&
                bytes_equal(path_directory + at + 8u, (const uint8_t *)name, length)) {
                child = get32(path_directory + at);
                kind = path_directory[at + 4u];
                break;
            }
        }
        if (!child) return -2;
        for (uint32_t i = 0; i < depth; ++i) if (visited[i] == child) return -5;
        visited[depth] = child;
        if (kind == 1) {
            if (*path || directory) return -20;
            uint64_t size, blocks;
            if (!load_file_inode(child, &size, block_out, &blocks)) return -5;
            *id_out = child;
            return 0;
        }
        if (!*path && !directory) return -21;
        parent = id;
        id = child;
        if (!load_directory_inode(id, &block)) return -5;
        if (*path == '/') ++path;
    }
    if (!directory) return -21;
    if (!read_path_directory(id, parent, block)) return -5;
    *id_out = id; *block_out = block;
    return 0;
}

int aether_afs_path_lookup(const char *path, struct aether_afs_file *file) {
    if (!file) return -22;
    uint32_t id;
    uint64_t start, size, blocks;
    int result = resolve_path(path, false, &id, &start);
    if (result) return result;
    if (!load_file_inode(id, &size, &start, &blocks)) return -5;
    file->inode_id = id;
    file->size = size;
    return 0;
}

int aether_afs_path_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_out) {
    if (!bytes_out || (!buffer && capacity)) return -22;
    *bytes_out = 0;
    uint32_t id;
    uint64_t block;
    int result = resolve_path(path, true, &id, &block);
    if (result) return result;
    uint32_t count = get32(path_directory + 8), needed = 0;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u, child = get32(path_directory + at);
        uint64_t size, start, blocks;
        for (uint32_t j = 0; j < path_directory[at + 5u]; ++j)
            if (path_directory[at + 8u + j] < 32u || path_directory[at + 8u + j] == 127u)
                return -5;
        if (path_directory[at + 4u] == 2) {
            if (!load_directory_inode(child, &start)) return -5;
            ++needed;
        } else if (!load_file_inode(child, &size, &start, &blocks)) return -5;
        needed += (uint32_t)path_directory[at + 5u] + 1u;
    }
    if (needed > capacity) return -7;
    uint32_t written = 0;
    for (uint32_t i = 2; i < count; ++i) {
        uint32_t at = 64u + i * 64u;
        for (uint32_t j = 0; j < path_directory[at + 5u]; ++j)
            buffer[written++] = (char)path_directory[at + 8u + j];
        if (path_directory[at + 4u] == 2) buffer[written++] = '/';
        buffer[written++] = '\n';
    }
    *bytes_out = written;
    return 0;
}

bool aether_afs_file_lookup(const char *name, struct aether_afs_file *file_out) {
    if (!mounted || !name || !file_out) return false;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = cached_directory[i];
    uint32_t name_length = 0;
    while (name_length <= 56u && name[name_length] != '\0') {
        if (name[name_length] == '/') return false;
        ++name_length;
    }
    if (name_length == 0 || name_length > 56u) return false;
    if (!bytes_equal(scratch, directory_magic, sizeof(directory_magic)) ||
        get16(scratch + 4) != 1 || get16(scratch + 6) != 64 ||
        crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET,
              AFS_CRC_DIR_OFFSET + 4u) != get32(scratch + AFS_CRC_DIR_OFFSET))
        return false;
    uint32_t count = get32(scratch + 8);
    if (count < 2 || count > 63) return false;
    for (uint32_t index = 2; index < count; ++index) {
        uint32_t entry_offset = 64u + index * 64u;
        uint32_t inode_id = get32(scratch + entry_offset);
        uint8_t kind = scratch[entry_offset + 4u];
        uint8_t stored_length = scratch[entry_offset + 5u];
        if (stored_length == 0 || stored_length > 56u) return false;
        if (kind == 2 && mounted_hierarchical) {
            uint64_t block;
            if (!load_directory_inode(inode_id, &block)) return false;
            continue;
        }
        if (kind != 1) return false;
        if (stored_length != name_length ||
            !bytes_equal(scratch + entry_offset + 8u, (const uint8_t *)name, name_length))
            continue;
        uint64_t file_size, extent_start, extent_blocks;
        if (!load_file_inode(inode_id, &file_size, &extent_start, &extent_blocks))
            return false;
        (void)extent_start;
        (void)extent_blocks;
        file_out->inode_id = inode_id;
        file_out->size = file_size;
        return true;
    }
    return false;
}

bool aether_afs_list(char *buffer, uint32_t capacity, uint32_t *bytes_out) {
    if (bytes_out) *bytes_out = 0;
    if (!mounted || !bytes_out || (!buffer && capacity != 0)) return false;
    for (uint32_t i = 0; i < AFS_BLOCK_SIZE; ++i) scratch[i] = cached_directory[i];
    if (!bytes_equal(scratch, directory_magic, sizeof(directory_magic)) ||
        get16(scratch + 4) != 1 || get16(scratch + 6) != 64 ||
        crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET,
              AFS_CRC_DIR_OFFSET + 4u) != get32(scratch + AFS_CRC_DIR_OFFSET))
        return false;
    uint32_t count = get32(scratch + 8);
    if (count < 2 || count > 63) return false;
    for (uint32_t index = 0; index < AFS_BLOCK_SIZE; ++index)
        directory_copy[index] = scratch[index];
    uint32_t needed = 0;
    for (uint32_t index = 2; index < count; ++index) {
        uint32_t entry_offset = 64u + index * 64u;
        uint8_t length = directory_copy[entry_offset + 5u];
        if (directory_copy[entry_offset + 4u] == 2 && mounted_hierarchical) {
            uint64_t block;
            if (!load_directory_inode(get32(directory_copy + entry_offset), &block)) return false;
            continue;
        }
        if (directory_copy[entry_offset + 4u] != 1 || length == 0 || length > 56u)
            return false;
        if (length == 1 && directory_copy[entry_offset + 8u] == '.') return false;
        if (length == 2 && directory_copy[entry_offset + 8u] == '.' &&
            directory_copy[entry_offset + 9u] == '.') return false;
        for (uint32_t byte = 0; byte < length; ++byte) {
            uint8_t value = directory_copy[entry_offset + 8u + byte];
            if (value == 0 || value == '/') return false;
        }
        if (needed > UINT32_MAX - (uint32_t)length - 1u) return false;
        needed += (uint32_t)length + 1u;
    }
    if (needed > capacity) return false;
    uint32_t written = 0;
    for (uint32_t index = 2; index < count; ++index) {
        uint32_t entry_offset = 64u + index * 64u;
        if (directory_copy[entry_offset + 4u] == 2 && mounted_hierarchical) continue;
        uint32_t inode_id = get32(directory_copy + entry_offset);
        uint8_t length = directory_copy[entry_offset + 5u];
        uint64_t file_size, extent_start, extent_blocks;
        if (!load_file_inode(inode_id, &file_size, &extent_start, &extent_blocks))
            return false;
        (void)file_size;
        (void)extent_start;
        (void)extent_blocks;
        for (uint32_t byte = 0; byte < length; ++byte)
            buffer[written++] = (char)directory_copy[entry_offset + 8u + byte];
        buffer[written++] = '\n';
    }
    *bytes_out = written;
    return true;
}

bool aether_afs_file_read(const struct aether_afs_file *file, uint64_t offset,
                          void *buffer, uint32_t capacity, uint32_t *bytes_read_out) {
    if (bytes_read_out) *bytes_read_out = 0;
    if (!mounted || !file || (!buffer && capacity != 0) || !bytes_read_out)
        return false;
    uint64_t size, extent_start, extent_blocks;
    if (!load_file_inode(file->inode_id, &size, &extent_start, &extent_blocks) ||
        size != file->size) return false;
    if (offset >= size || capacity == 0) return true;
    uint64_t remaining = size - offset;
    uint32_t wanted = remaining < capacity ? (uint32_t)remaining : capacity;
    uint8_t *out = (uint8_t *)buffer;
    uint32_t copied = 0;
    while (copied < wanted) {
        uint64_t file_offset = offset + copied;
        uint64_t block_index = file_offset / AFS_BLOCK_SIZE;
        uint32_t within_block = (uint32_t)(file_offset % AFS_BLOCK_SIZE);
        if (block_index >= extent_blocks) return false;
        uint64_t needed = ((uint64_t)within_block + wanted - copied +
                           AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE;
        uint64_t available = extent_blocks - block_index;
        uint32_t batch_blocks = (uint32_t)(needed < 4u ? needed : 4u);
        if (batch_blocks > available) batch_blocks = (uint32_t)available;
        if (!batch_blocks ||
            !aether_block_read_sectors((extent_start + block_index) *
                                       AFS_SECTORS_PER_BLOCK,
                                       file_read_batch,
                                       (size_t)batch_blocks * AFS_SECTORS_PER_BLOCK))
            return false;
        /* One-block reads can overlap the following block through the
           driver's read-ahead cache. Multi-block requests already include it. */
        if (batch_blocks == 1u && block_index + 1u < extent_blocks &&
            block_index + 1u <= (size - 1u) / AFS_BLOCK_SIZE)
            (void)aether_block_prefetch(
                (extent_start + block_index + 1u) * AFS_SECTORS_PER_BLOCK,
                AFS_SECTORS_PER_BLOCK);
        uint32_t chunk = batch_blocks * AFS_BLOCK_SIZE - within_block;
        if (chunk > wanted - copied) chunk = wanted - copied;
        for (uint32_t i = 0; i < chunk; ++i)
            out[copied + i] = file_read_batch[within_block + i];
        copied += chunk;
    }
    *bytes_read_out = copied;
    return true;
}

bool aether_afs_file_selftest(void) {
    static const char expected_name[] = "payload.bin";
    static uint8_t buffer[4u * AFS_BLOCK_SIZE] __attribute__((aligned(16)));
    struct aether_afs_file file;
    if (!aether_afs_file_lookup(expected_name, &file) || file.size != 9000 ||
        aether_afs_file_lookup("missing.bin", &file)) return false;
    for (uint64_t offset = 0; offset < 9000;) {
        uint32_t actual = 0;
        if (!aether_afs_file_read(&file, offset, buffer, sizeof(buffer), &actual))
            return false;
        uint32_t expected_count = 9000u - (uint32_t)offset;
        if (expected_count > sizeof(buffer)) expected_count = sizeof(buffer);
        if (actual != expected_count) return false;
        for (uint32_t i = 0; i < actual; ++i)
            if (buffer[i] != (uint8_t)(((offset + i) * 17u + 3u) & 0xffu))
                return false;
        offset += actual;
    }
    uint32_t eof_bytes = UINT32_MAX;
    if (!aether_afs_file_read(&file, file.size, buffer, sizeof(buffer), &eof_bytes))
        return false;
    return eof_bytes == 0;
}
