#include "include/aether.h"
#include "ipv6_control.h"

int aether_main(void) {
    uint8_t mac[6], address[16];
    uint8_t incoming[AETHER_NET_MAX_FRAME], outgoing[AETHER_NET_MAX_FRAME];
    if (aether_call1(AETHER_SYS_NET_GET_MAC, (uintptr_t)mac) != 0) {
        aether_write("AETHER IPV6 CONTROL NO NETWORK\n", 31);
        return 1;
    }
    aether_ipv6_link_local(mac, address);
    size_t probe_length = aether_ipv6_dad_probe(mac, address, outgoing, sizeof(outgoing));
    if (!probe_length || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing,
                                     probe_length) != (int64_t)probe_length) {
        aether_write("AETHER IPV6 DAD SEND FAILED\n", 28);
        return 1;
    }
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started < AETHER_CLOCK_HZ) {
        uint64_t length = 0;
        int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)incoming,
                                      sizeof(incoming), (uintptr_t)&length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result < 0 || (uint64_t)result != length) return 1;
        if (aether_ipv6_dad_conflict(incoming, (size_t)length, mac, address)) {
            aether_write("AETHER IPV6 DAD DUPLICATE\n", 25);
            return 1;
        }
    }
    aether_write("AETHER IPV6 CONTROL READY\n", 26);
    for (;;) {
        uint64_t length = 0;
        int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE,
                                      (uintptr_t)incoming, sizeof(incoming),
                                      (uintptr_t)&length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result < 0 || (uint64_t)result != length) {
            aether_write("AETHER IPV6 CONTROL RECEIVE FAILED\n", 35);
            return 1;
        }
        size_t reply_length = 0;
        if (!aether_ipv6_control_reply(incoming, (size_t)length, mac, address,
                                       outgoing, sizeof(outgoing), &reply_length)) continue;
        result = aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, reply_length);
        if (result != (int64_t)reply_length) {
            aether_write("AETHER IPV6 CONTROL SEND FAILED\n", 32);
            return 1;
        }
    }
}
