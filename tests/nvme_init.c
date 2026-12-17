#include "include/aether.h"

static uint8_t data[65536];
static int check(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = 0;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"saved.bin", 9, 0,
                                (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) return 0;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 17u + value)) return 0;
    return 1;
}
static int write_value(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 17u + value);
    return aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"saved.bin", 9,
                            (uintptr_t)data, sizeof(data), 0, 0) == sizeof(data);
}
int aether_main(void) {
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"saved.bin", 9, 0,
                                 (uintptr_t)data, sizeof(data), 0);
    if (n == -AETHER_ENOENT) {
        if (!write_value(1) || !check(1) || !write_value(2) || !check(2)) goto fail;
        aether_write("AETHER NVME WRITE PASS\n", sizeof("AETHER NVME WRITE PASS\n") - 1);
    } else {
        if (!check(2) || !write_value(3) || !check(3)) goto fail;
        aether_write("AETHER NVME REMOUNT PASS\n", sizeof("AETHER NVME REMOUNT PASS\n") - 1);
    }
    return 0;
fail:
    aether_write("AETHER NVME TEST FAILED\n", sizeof("AETHER NVME TEST FAILED\n") - 1);
    return 1;
}
