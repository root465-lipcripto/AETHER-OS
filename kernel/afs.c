#include "afs.h"

#include "virtio_blk.h"

#define AFS_BLOCK_SIZE 4096u
#define AFS_SECTORS_PER_BLOCK 8u
#define AFS_INODE_SIZE 128u
#define AFS_MAX_BLOCKS (UINT64_C(1) << 20)
#define AFS_CRC_SUPER_OFFSET 104u
#define AFS_CRC_INODE_OFFSET 124u
#define AFS_CRC_DIR_OFFSET 60u

static const uint8_t super_magic[8] = {'A','E','T','H','E','R','F','S'};
static const uint8_t inode_magic[4] = {'A','I','N','O'};
static const uint8_t directory_magic[4] = {'A','D','I','R'};
static uint8_t superblock[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static uint8_t scratch[AFS_BLOCK_SIZE] __attribute__((aligned(16)));
static bool mounted;
static uint64_t mounted_blocks;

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
    uint64_t first_sector = block * AFS_SECTORS_PER_BLOCK;
    for (uint32_t i = 0; i < AFS_SECTORS_PER_BLOCK; ++i) {
        if (!aether_virtio_blk_read_sector(first_sector + i,
                output + (uint64_t)i * 512u)) return false;
    }
    return true;
}

static bool validate_bitmap(uint64_t total, uint64_t bitmap_start,
                            uint64_t bitmap_blocks, uint64_t inode_start,
                            uint64_t inode_blocks, uint64_t root_dir,
                            uint64_t backup, uint32_t expected_crc) {
    uint32_t crc = UINT32_MAX;
    uint64_t bit_index = 0;
    for (uint64_t block = 0; block < bitmap_blocks; ++block) {
        if (!read_fs_block(bitmap_start + block, scratch)) return false;
        crc = crc_update(crc, scratch, AFS_BLOCK_SIZE, UINT32_MAX, UINT32_MAX);
        for (uint32_t byte = 0; byte < AFS_BLOCK_SIZE; ++byte) {
            uint8_t value = scratch[byte];
            for (uint32_t bit = 0; bit < 8; ++bit, ++bit_index) {
                bool allocated = (value & (1u << bit)) != 0;
                bool must_be_allocated = bit_index >= total || bit_index == 0 ||
                    (bit_index >= bitmap_start && bit_index < bitmap_start + bitmap_blocks) ||
                    (bit_index >= inode_start && bit_index < inode_start + inode_blocks) ||
                    bit_index == root_dir || bit_index == backup;
                if (must_be_allocated && !allocated) return false;
            }
        }
    }
    return ~crc == expected_crc;
}

bool aether_afs_mount_readonly(void) {
    mounted = false;
    mounted_blocks = 0;
    uint64_t device_sectors = aether_virtio_blk_sector_count();
    if (device_sectors < 256u * AFS_SECTORS_PER_BLOCK ||
        device_sectors % AFS_SECTORS_PER_BLOCK != 0) return false;
    mounted_blocks = device_sectors / AFS_SECTORS_PER_BLOCK;
    if (!read_fs_block(0, superblock)) goto fail;
    if (!bytes_equal(superblock, super_magic, sizeof(super_magic)) ||
        get16(superblock + 8) != 1 || get16(superblock + 10) != 128 ||
        get32(superblock + 12) != AFS_BLOCK_SIZE ||
        get64(superblock + 96) != 0 ||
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
    if (total > AFS_MAX_BLOCKS || total * AFS_SECTORS_PER_BLOCK != device_sectors ||
        bitmap_start != 1 || bitmap_blocks != (total + 32767u) / 32768u ||
        inode_start != bitmap_start + bitmap_blocks ||
        inode_count != (total / 8u < 64u ? 64u : (total / 8u > 4096u ? 4096u : total / 8u)) ||
        get32(superblock + 80) != 1 || get32(superblock + 84) != AFS_INODE_SIZE ||
        inode_blocks != (inode_count * AFS_INODE_SIZE + AFS_BLOCK_SIZE - 1u) / AFS_BLOCK_SIZE ||
        data_start != inode_start + inode_blocks || root_dir != data_start ||
        backup != total - 1u || root_dir >= backup) goto fail;

    mounted_blocks = total;
    if (!read_fs_block(backup, scratch) ||
        !bytes_equal(superblock, scratch, AFS_BLOCK_SIZE) ||
        !validate_bitmap(total, bitmap_start, bitmap_blocks, inode_start,
                         inode_blocks, root_dir, backup, get32(superblock + 108)))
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
        get32(scratch + 8) != 2 ||
        crc32(scratch, AFS_BLOCK_SIZE, AFS_CRC_DIR_OFFSET,
              AFS_CRC_DIR_OFFSET + 4u) != get32(scratch + AFS_CRC_DIR_OFFSET))
        goto fail;
    if (get32(scratch + 64) != 1 || scratch[68] != 2 || scratch[69] != 1 ||
        scratch[72] != '.' || get32(scratch + 128) != 1 ||
        scratch[132] != 2 || scratch[133] != 2 ||
        scratch[136] != '.' || scratch[137] != '.') goto fail;

    mounted = true;
    return true;
fail:
    mounted_blocks = 0;
    return false;
}

bool aether_afs_is_mounted(void) { return mounted; }
uint64_t aether_afs_block_count(void) { return mounted ? mounted_blocks : 0; }
