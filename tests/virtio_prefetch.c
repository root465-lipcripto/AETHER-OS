/* Run as init with a three-block payload.bin on a disposable AFS volume. */
#include "include/aether.h"

static uint8_t replacement[12288];

static int64_t read_at(uint64_t offset, uint8_t *buffer, size_t size) {
    static const char name[] = "payload.bin";
    return aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name) - 1,
                           offset, (uintptr_t)buffer, size, 0);
}

int aether_main(void) {
    uint8_t sample[32];
    if (read_at(0, sample, sizeof(sample)) != sizeof(sample)) goto failed;
    for (unsigned i = 0; i < sizeof(sample); ++i)
        if (sample[i] != (uint8_t)(i * 17u + 3u)) goto failed;
    /* Let the device complete the read-ahead while this task is runnable. */
    uint64_t start = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start < 5u)
        aether_call1(AETHER_SYS_WAIT_EVENT, 5);
    if (read_at(4096, sample, sizeof(sample)) != sizeof(sample)) goto failed;
    for (unsigned i = 0; i < sizeof(sample); ++i)
        if (sample[i] != (uint8_t)((4096u + i) * 17u + 31u + 3u)) goto failed;
    if (read_at(8192, sample, sizeof(sample)) != sizeof(sample)) goto failed;
    for (unsigned i = 0; i < sizeof(sample); ++i)
        if (sample[i] != (uint8_t)((8192u + i) * 17u + 62u + 3u)) goto failed;
    for (unsigned i = 0; i < sizeof(replacement); ++i)
        replacement[i] = (uint8_t)((i * 17u + (i / 4096u) * 31u + 3u) ^ 0x5au);
    static const char name[] = "payload.bin";
    if (aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)name, sizeof(name) - 1,
                        (uintptr_t)replacement, sizeof(replacement), 0, 0) != sizeof(replacement))
        goto failed;
    if (read_at(4096, sample, sizeof(sample)) != sizeof(sample)) goto failed;
    for (unsigned i = 0; i < sizeof(sample); ++i)
        if (sample[i] != replacement[4096u + i]) goto failed;
    aether_write("AETHER VIRTIO PREFETCH PASS\n", sizeof("AETHER VIRTIO PREFETCH PASS\n") - 1);
    return 0;
failed:
    aether_write("AETHER VIRTIO PREFETCH FAILED\n", sizeof("AETHER VIRTIO PREFETCH FAILED\n") - 1);
    return 1;
}
