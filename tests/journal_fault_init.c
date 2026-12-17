#include "include/aether.h"

static uint8_t data[8193];

static int write_value(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 13u + value);
    return (int)aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"payload.bin", 11,
                                (uintptr_t)data, sizeof(data), 0, 0);
}

static int check_value(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = 0;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11,
                                0, (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) return 0;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 13u + value)) return 0;
    return 1;
}

int aether_main(void) {
    if (write_value(1) != -AETHER_EIO ||
        !check_value(TEST_PHASE < 5 ? 0 : 1) ||
        write_value(2) != sizeof(data) || !check_value(2)) goto failed;
    aether_write("AETHER JOURNAL FAULT PASS\n", sizeof("AETHER JOURNAL FAULT PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER ASYNC WRITE FAILED\n", sizeof("AETHER ASYNC WRITE FAILED\n") - 1);
    return 1;
}
