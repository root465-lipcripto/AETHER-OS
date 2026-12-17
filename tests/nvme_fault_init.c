#include "include/aether.h"
static uint8_t data[8193];
static int write_value(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 13u + value);
    return aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"payload.bin", 11,
                           (uintptr_t)data, sizeof(data), 0, 0);
}
static int check(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = 0;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11,
                                0, (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) return 0;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 13u + value)) return 0;
    return 1;
}
int aether_main(void) {
    if (write_value(1) != -AETHER_EIO || !check(0) ||
        write_value(2) != sizeof(data) || !check(2)) {
        aether_write("AETHER NVME TEST FAILED\n", sizeof("AETHER NVME TEST FAILED\n") - 1);
        return 1;
    }
    aether_write("AETHER NVME RECOVERY PASS\n", sizeof("AETHER NVME RECOVERY PASS\n") - 1);
    return 0;
}
