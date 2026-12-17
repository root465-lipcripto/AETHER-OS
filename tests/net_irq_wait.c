/* Run as init on a disposable AFS image. */
#include "include/aether.h"

int aether_main(void) {
    uint8_t frame[1514];
    uint64_t length = 0;
    static const char waiting[] = "AETHER NET WAIT ARMED\n";
    static const char passed[] = "AETHER NET WAIT PASS\n";
    static const char irq_wake[] = "AETHER NET WAIT IRQ WAKE\n";
    static const char poll_wake[] = "AETHER NET WAIT POLL WAKE\n";
    if (aether_call1(AETHER_SYS_NET_WAIT, 1001) != -AETHER_EINVAL ||
        aether_call1(AETHER_SYS_NET_WAIT, 0) != 0) return 1;
    aether_write(waiting, sizeof(waiting) - 1);
    for (unsigned attempt = 0; attempt < 500; ++attempt) {
        int64_t event = aether_call1(AETHER_SYS_NET_WAIT, 500);
        if (event < 0) return 1;
        if (!event) continue;
        int64_t n = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)frame,
                                sizeof(frame), (uintptr_t)&length);
        if (n == -AETHER_EAGAIN) continue;
        if (n != 60 || length != 60 || frame[12] != 0x88 || frame[13] != 0xb5 ||
            frame[14] != 'I' || frame[15] != 'R' || frame[16] != 'Q') return 1;
        if (event == 2) aether_write(irq_wake, sizeof(irq_wake) - 1);
        else aether_write(poll_wake, sizeof(poll_wake) - 1);
        aether_write(passed, sizeof(passed) - 1);
        return 0;
    }
    return 1;
}
