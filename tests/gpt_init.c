#include "include/aether.h"
static uint8_t bytes[8193];
static int matches(unsigned value) {
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"saved.bin", 9, 0,
                                (uintptr_t)bytes, sizeof(bytes), 0);
    if (n != sizeof(bytes)) return 0;
    for (unsigned i=0; i<sizeof(bytes); ++i)
        if (bytes[i] != (uint8_t)(i*17u+value)) return 0;
    return 1;
}
static int save(unsigned value) {
    for (unsigned i=0; i<sizeof(bytes); ++i) bytes[i]=(uint8_t)(i*17u+value);
    return aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)"saved.bin", 9,
                            (uintptr_t)bytes, sizeof(bytes), 0, 0) == sizeof(bytes);
}
int aether_main(void) {
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"saved.bin", 9, 0,
                                (uintptr_t)bytes, sizeof(bytes), 0);
    if (n == -AETHER_ENOENT && save(1) && matches(1)) {
        aether_write("AETHER GPT WRITE PASS\n", sizeof("AETHER GPT WRITE PASS\n")-1);
        return 0;
    }
    if (n == sizeof(bytes) && matches(1) && save(2) && matches(2)) {
        aether_write("AETHER GPT REMOUNT PASS\n", sizeof("AETHER GPT REMOUNT PASS\n")-1);
        return 0;
    }
    aether_write("AETHER GPT FAILED\n", sizeof("AETHER GPT FAILED\n")-1);
    return 1;
}
