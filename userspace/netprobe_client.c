#include "include/aether.h"

static void fail(const char *message, size_t length) {
    aether_write(message, length);
    aether_exit(1);
}

int aether_main(void) {
    uint8_t mac[6];
    int64_t result = aether_call1(AETHER_SYS_NET_GET_MAC, (uintptr_t)mac);
    if (result != 0) fail("AETHER NET USER MAC FAILED\n", 27);

    uint8_t frame[AETHER_NET_MAX_FRAME] = {0};
    if (aether_call1(AETHER_SYS_NET_GET_MAC, 1) != -AETHER_EFAULT ||
        aether_call2(AETHER_SYS_NET_FRAME_SEND, 1, 0) != -AETHER_EINVAL ||
        aether_call2(AETHER_SYS_NET_FRAME_SEND, 1, sizeof(frame) + 1) != -AETHER_E2BIG ||
        aether_call2(AETHER_SYS_NET_FRAME_SEND, 1, 14) != -AETHER_EFAULT ||
        aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)frame, 0,
                     (uintptr_t)mac) != -AETHER_EINVAL ||
        aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)frame,
                     sizeof(frame) + 1, (uintptr_t)mac) != -AETHER_E2BIG ||
        aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, 1, 14,
                     (uintptr_t)mac) != -AETHER_EFAULT ||
        aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)frame, 14,
                     (uintptr_t)frame + 2) != -AETHER_EINVAL)
        fail("AETHER NET USER ABI FAILED\n", 27);
    aether_write("AETHER NET USER ABI PASS\n", 25);
    for (size_t i = 0; i < 6; ++i) frame[i] = 0xff;
    for (size_t i = 0; i < 6; ++i) frame[6 + i] = mac[i];
    frame[12] = 0x88;
    frame[13] = 0xb5;
    static const char tx[] = "AETHER-USER-TX";
    for (size_t i = 0; i < sizeof(tx) - 1; ++i) frame[14 + i] = (uint8_t)tx[i];
    result = aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)frame,
                          14 + sizeof(tx) - 1);
    if (result != (int64_t)(14 + sizeof(tx) - 1))
        fail("AETHER NET USER TX FAILED\n", 26);
    aether_write("AETHER NET USER TX PASS\n", 24);

    for (uint32_t attempt = 0; attempt < 2000000; ++attempt) {
        uint64_t received_length = 0;
        result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE,
                              (uintptr_t)frame, sizeof(frame),
                              (uintptr_t)&received_length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result < 0 || (uint64_t)result != received_length ||
            received_length < 14 || frame[12] != 0x08 || frame[13] != 0x00)
            fail("AETHER NET USER RX FAILED\n", 26);

        static const char rx[] = "AETHER-USER-RX";
        for (size_t i = 14; i + sizeof(rx) - 1 <= received_length; ++i) {
            size_t j = 0;
            while (j < sizeof(rx) - 1 && frame[i + j] == (uint8_t)rx[j]) ++j;
            if (j == sizeof(rx) - 1) {
                aether_write("AETHER NET USER RX PASS\n", 24);
                aether_exit(0);
            }
        }
        fail("AETHER NET USER RX CONTENT FAILED\n", 34);
    }
    fail("AETHER NET USER RX TIMEOUT\n", 27);
    return 1;
}
