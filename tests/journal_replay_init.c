#include "include/aether.h"

static uint8_t data[8193];

int aether_main(void) {
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"payload.bin", 11,
                                0, (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) goto failed;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 13u)) goto failed;
    aether_write("AETHER JOURNAL REPLAY PASS\n", sizeof("AETHER JOURNAL REPLAY PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER ASYNC WRITE FAILED\n", sizeof("AETHER ASYNC WRITE FAILED\n") - 1);
    return 1;
}
