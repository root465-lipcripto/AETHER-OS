#include "include/aether.h"

static uint8_t data[512];

int aether_main(void) {
    static const char name[] = "payload.bin";
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name) - 1,
                                0, (uintptr_t)data, sizeof(data), 0);
    if (n != -AETHER_EIO) goto failed;
    n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name) - 1,
                        0, (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) goto failed;
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 13u + 7u)) goto failed;
    aether_write("AETHER STORAGE ERROR RECOVERY PASS\n",
                 sizeof("AETHER STORAGE ERROR RECOVERY PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER STORAGE WAIT FAILED\n", sizeof("AETHER STORAGE WAIT FAILED\n") - 1);
    return 1;
}
