#include "include/aether.h"
#include "ipv6_control.h"
#include "ipv6_neighbor.h"
#include "include/neighbor_protocol.h"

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
    struct aether_neighbor_cache cache = {0};
    struct aether_neighbor_request request;
    uint8_t message[64];
    struct aether_neighbor_result response = {0};
    uint64_t requester = 0, last_probe = 0;
    unsigned probes = 0;
    bool resolving = false, responding = false;
    for (;;) {
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (!resolving && !responding) {
            int64_t received = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM,
                (uintptr_t)message, sizeof(message), (uintptr_t)&requester);
            if (received >= 0) {
                response = (struct aether_neighbor_result){.operation = AETHER_NEIGHBOR_RESULT};
                responding = true;
                if (received == sizeof(request)) {
                    request.operation = message[0];
                    for (unsigned i = 0; i < 16; ++i) request.address[i] = message[i + 1];
                }
                if (received != sizeof(request) || request.operation != AETHER_NEIGHBOR_RESOLVE ||
                    !aether_neighbor_on_link(request.address)) {
                    response.status = AETHER_NEIGHBOR_INVALID;
                } else {
                    bool self = true;
                    for (unsigned i = 0; i < 16; ++i) if (request.address[i] != address[i]) self = false;
                    if (self) response.status = AETHER_NEIGHBOR_INVALID;
                    else if (aether_neighbor_lookup(&cache, request.address, now, response.mac))
                        response.status = AETHER_NEIGHBOR_OK;
                    else {
                        responding = false;
                        resolving = true;
                        probes = 0;
                    }
                }
            }
        }
        if (resolving && (!probes || now - last_probe >= AETHER_NEIGHBOR_RETRY_TICKS)) {
            if (probes >= AETHER_NEIGHBOR_MAX_PROBES) {
                resolving = false; responding = true;
                response.status = AETHER_NEIGHBOR_TIMEOUT;
            } else {
                size_t size = aether_neighbor_solicit(mac, address, request.address,
                                                      outgoing, sizeof(outgoing));
                if (!size || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, size) != (int64_t)size) {
                    resolving = false; responding = true;
                    response.status = AETHER_NEIGHBOR_IO_ERROR;
                } else {
                    ++probes;
                    last_probe = now;
                }
            }
        }
        if (responding) {
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, requester,
                                        (uintptr_t)&response, sizeof(response));
            if (sent != -AETHER_EAGAIN) responding = false;
        }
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
        if (resolving && aether_neighbor_advertisement(incoming, (size_t)length, mac, address,
                                                        request.address, response.mac)) {
            aether_neighbor_confirm(&cache, request.address, response.mac, now);
            response.status = AETHER_NEIGHBOR_OK;
            resolving = false; responding = true;
            continue;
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
