/* Booted as init on a disposable AFS image by the VirtIO PCI integration test. */
#include "include/aether.h"

int aether_main(void) {
    static const char name[] = "persist.bin";
    static const uint8_t expected[] = {0x41,0x45,0x54,0x48,0x45,0x52,0,0xff};
    uint8_t data[sizeof(expected)];
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name)-1,
                              0, (uintptr_t)data, sizeof(data), 0);
    bool created = n == -AETHER_ENOENT;
    if (created) {
        n = aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)name, sizeof(name)-1,
                           (uintptr_t)expected, sizeof(expected), 0, 0);
        if (n != sizeof(expected)) goto failed;
        n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, sizeof(name)-1,
                           0, (uintptr_t)data, sizeof(data), 0);
    }
    if (n != sizeof(expected)) goto failed;
    for (unsigned i=0; i<sizeof(expected); ++i) if (data[i] != expected[i]) goto failed;
    if (created) aether_write("AETHER VIRTIO AFS CREATED\n", sizeof("AETHER VIRTIO AFS CREATED\n")-1);
    else aether_write("AETHER VIRTIO AFS PERSISTED\n", sizeof("AETHER VIRTIO AFS PERSISTED\n")-1);
    return 0;
failed:
    aether_write("AETHER VIRTIO AFS FAILED\n", sizeof("AETHER VIRTIO AFS FAILED\n")-1);
    return 1;
}
