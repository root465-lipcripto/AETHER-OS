#include "afs.h"
#include "block.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static FILE *disk;
static uint64_t sectors, reads, writes;
static size_t largest_read;
static int fail_read;

uint64_t aether_block_sector_count(void) { return sectors; }
bool aether_block_flush_supported(void) { return true; }
bool aether_block_flush(void) { return true; }
bool aether_block_recover(void) { return true; }

bool aether_block_read_sectors(uint64_t sector, void *buffer, size_t count) {
    ++reads;
    if (count > largest_read) largest_read = count;
    if (fail_read || sector > sectors || count > sectors - sector) return false;
    return fseek(disk, (long)(sector * 512), SEEK_SET) == 0 &&
        fread(buffer, 512, count, disk) == count;
}
bool aether_block_write_sectors(uint64_t sector, const void *buffer, size_t count) {
    ++writes;
    if (sector > sectors || count > sectors - sector) return false;
    return fseek(disk, (long)(sector * 512), SEEK_SET) == 0 &&
        fwrite(buffer, 512, count, disk) == count;
}
bool aether_block_prefetch(uint64_t sector, size_t count) {
    (void)sector; (void)count;
    return false;
}

static void check_file(const char *name, const char *expected) {
    struct aether_afs_file file;
    uint64_t before = reads, extent, generation;
    assert(aether_afs_file_lookup(name, &file));
    assert(aether_afs_read_extent(&file, &extent, &generation));
    assert(reads == before);
    char data[64] = {0};
    uint32_t actual = 0;
    assert(aether_afs_file_read(&file, 0, data, sizeof(data), &actual));
    assert(actual == strlen(expected) && memcmp(data, expected, actual) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    disk = fopen(argv[1], "r+b");
    assert(disk && fseek(disk, 0, SEEK_END) == 0);
    long size = ftell(disk);
    assert(size > 0 && size % 512 == 0);
    sectors = (uint64_t)size / 512;
    assert(aether_afs_mount());
    struct aether_afs_space_info space;
    assert(aether_afs_get_space(&space));
    assert(space.total_blocks == aether_afs_block_count() && space.free_blocks < space.total_blocks &&
           space.block_size == 4096 && space.reserved == 0);
    uint64_t initial_free = space.free_blocks;
    uint64_t before = reads;
    char listing[4096];
    uint32_t length;
    struct aether_afs_file missing;
    assert(aether_afs_list(listing, sizeof(listing), &length) && length > 0);
    assert(!aether_afs_file_lookup("missing", &missing));
    check_file("file00", "");
    check_file("file35", "");
    assert(reads == before);
    struct aether_afs_file bulk;
    static uint8_t bulk_data[32768];
    assert(aether_afs_file_lookup("bulk", &bulk) && bulk.size == sizeof(bulk_data));
    largest_read = 0;
    before = reads;
    uint32_t actual = 0;
    assert(aether_afs_file_read(&bulk, 0, bulk_data, sizeof(bulk_data), &actual));
    assert(actual == sizeof(bulk_data) && reads == before + 2 && largest_read == 32);
    for (size_t i = 0; i < sizeof(bulk_data); ++i)
        assert(bulk_data[i] == (uint8_t)(i * 17u + 31u));
    uint8_t unaligned[8192];
    largest_read = 0;
    before = reads;
    assert(aether_afs_file_read(&bulk, 4095, unaligned, sizeof(unaligned), &actual));
    assert(actual == sizeof(unaligned) && reads == before + 1 && largest_read == 24);
    for (size_t i = 0; i < sizeof(unaligned); ++i)
        assert(unaligned[i] == (uint8_t)((i + 4095u) * 17u + 31u));
    before = reads;
    /* Inode 37 is in the second inode-table block. */
    assert(aether_afs_file_write("file35", "first", 5));
    assert(aether_afs_file_write("file34", "second", 6));
    assert(aether_afs_file_write("newfile", "third", 5));
    assert(aether_afs_get_space(&space) && space.free_blocks < initial_free);
    assert(reads == before && writes > 0);
    check_file("file35", "first");
    check_file("file34", "second");
    check_file("newfile", "third");
    uint64_t before_writes = writes;
    assert(aether_afs_file_rename("newfile", "file35") == -17);
    assert(aether_afs_file_rename("newfile", "newfile") == -17);
    assert(aether_afs_file_rename("missing", "unused") == -2);
    assert(aether_afs_file_rename("newfile", "../bad") == -22);
    assert(aether_afs_file_rename("newfile", "") == -22);
    assert(writes == before_writes);
    assert(aether_afs_file_rename("newfile", "renamed-file") == 0);
    assert(!aether_afs_file_lookup("newfile", &missing));
    check_file("renamed-file", "third");
    before_writes = writes;
    assert(aether_afs_file_delete("missing") == -2);
    assert(aether_afs_file_delete("../bad") == -22);
    assert(aether_afs_file_delete("") == -22);
    assert(writes == before_writes);
    struct aether_afs_file old_file, replacement;
    uint64_t old_extent, new_extent, generation;
    assert(aether_afs_file_lookup("file35", &old_file));
    assert(aether_afs_read_extent(&old_file, &old_extent, &generation));
    assert(aether_afs_file_delete("file35") == 0); /* second inode-table block */
    assert(aether_afs_file_delete("file00") == 0); /* empty, first directory entry */
    assert(aether_afs_file_delete("renamed-file") == 0); /* last entry */
    assert(aether_afs_get_space(&space) && space.free_blocks > initial_free - 3u);
    assert(!aether_afs_file_lookup("file35", &missing));
    assert(aether_afs_file_write("reused", "again", 5));
    assert(aether_afs_file_lookup("reused", &replacement));
    assert(aether_afs_read_extent(&replacement, &new_extent, &generation));
    assert(old_extent == new_extent);
    check_file("reused", "again");
    assert(aether_afs_mount());
    assert(!aether_afs_file_lookup("file35", &missing));
    check_file("file34", "second");
    check_file("reused", "again");
    fail_read = 1;
    assert(!aether_afs_mount() && !aether_afs_is_mounted() && !aether_afs_get_space(&space));
    fail_read = 0;
    assert(aether_afs_mount());
    check_file("reused", "again");
    assert(fclose(disk) == 0);
    puts("AFS metadata cache, batched file reads, multi-block inode updates and remount passed");
    return 0;
}
