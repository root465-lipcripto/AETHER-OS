#include "include/aether.h"

static uint8_t data[65536];
static void write_result(int64_t result) {
    static const char digits[] = "0123456789abcdef";
    static const char label[] = "AETHER NVME TEST DETAIL: read result=0x";
    char text[16];
    uint64_t value = (uint64_t)result;
    for (unsigned i = 0; i < sizeof(text); ++i)
        text[sizeof(text) - 1u - i] = digits[(value >> (i * 4u)) & 15u];
    aether_write(label, sizeof(label) - 1u);
    aether_write(text, sizeof(text));
    aether_write("\n", 1);
}
static int check(unsigned value) {
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = 0;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)"saved.bin", 9, 0,
                                (uintptr_t)data, sizeof(data), 0);
    if (n != sizeof(data)) {
        write_result(n);
        return 0;
    }
    for (unsigned i = 0; i < sizeof(data); ++i)
        if (data[i] != (uint8_t)(i * 17u + value)) {
            aether_write("AETHER NVME TEST DETAIL: read data mismatch\n",
                         sizeof("AETHER NVME TEST DETAIL: read data mismatch\n") - 1);
            return 0;
        }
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
        if (!write_value(1)) goto fail_write_one;
        if (!check(1)) goto fail_check_one;
        if (!write_value(2)) goto fail_write_two;
        if (!check(2)) goto fail_check_two;
        aether_write("AETHER NVME WRITE PASS\n", sizeof("AETHER NVME WRITE PASS\n") - 1);
    } else {
        if (!check(2)) goto fail_check_remounted;
        if (!write_value(3)) goto fail_replace;
        if (!check(3)) goto fail_check_replaced;
        aether_write("AETHER NVME REMOUNT PASS\n", sizeof("AETHER NVME REMOUNT PASS\n") - 1);
    }
    return 0;
fail_write_one:
    aether_write("AETHER NVME TEST DETAIL: first write failed\n",
                 sizeof("AETHER NVME TEST DETAIL: first write failed\n") - 1);
    goto fail;
fail_check_one:
    aether_write("AETHER NVME TEST DETAIL: first readback failed\n",
                 sizeof("AETHER NVME TEST DETAIL: first readback failed\n") - 1);
    goto fail;
fail_write_two:
    aether_write("AETHER NVME TEST DETAIL: replacement write failed\n",
                 sizeof("AETHER NVME TEST DETAIL: replacement write failed\n") - 1);
    goto fail;
fail_check_two:
    aether_write("AETHER NVME TEST DETAIL: replacement readback failed\n",
                 sizeof("AETHER NVME TEST DETAIL: replacement readback failed\n") - 1);
    goto fail;
fail_check_remounted:
    aether_write("AETHER NVME TEST DETAIL: remount readback failed\n",
                 sizeof("AETHER NVME TEST DETAIL: remount readback failed\n") - 1);
    goto fail;
fail_replace:
    aether_write("AETHER NVME TEST DETAIL: remount replacement failed\n",
                 sizeof("AETHER NVME TEST DETAIL: remount replacement failed\n") - 1);
    goto fail;
fail_check_replaced:
    aether_write("AETHER NVME TEST DETAIL: remount replacement readback failed\n",
                 sizeof("AETHER NVME TEST DETAIL: remount replacement readback failed\n") - 1);
    goto fail;
fail:
    aether_write("AETHER NVME TEST FAILED\n", sizeof("AETHER NVME TEST FAILED\n") - 1);
    return 1;
}
