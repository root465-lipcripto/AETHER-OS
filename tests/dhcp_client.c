#include "include/aether.h"
#include "include/router_protocol.h"

static void fail(const char *message, size_t length) {
    aether_write(message, length);
    aether_exit(1);
}
static unsigned read32(const uint8_t *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}
static void write_hex_state(const uint8_t *result) {
    static const char hex[] = "0123456789abcdef";
    char output[] = "AETHER DHCP S=00 F=00 A=00000000000000000000000000000000\n";
    output[14] = hex[result[1] >> 4]; output[15] = hex[result[1] & 15];
    output[19] = hex[result[2] >> 4]; output[20] = hex[result[2] & 15];
    for (unsigned i = 0; i < 16; ++i) {
        output[24 + i * 2] = hex[result[4 + i] >> 4];
        output[25 + i * 2] = hex[result[4 + i] & 15];
    }
    aether_write(output, sizeof(output) - 1);
}
static int query(uint64_t service, unsigned kind, unsigned index, uint8_t *reply) {
    uint8_t request[3] = {AETHER_ROUTER_QUERY, (uint8_t)kind, (uint8_t)index};
    uint64_t sender = 0;
    int64_t sent;
    do {
        sent = aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request));
        if (sent == -AETHER_EAGAIN) (void)aether_call0(AETHER_SYS_YIELD);
    } while (sent == -AETHER_EAGAIN);
    if (sent != sizeof(request)) {
        if (sent == -AETHER_EACCES) aether_write("AETHER DHCP IPC DENIED\n", sizeof("AETHER DHCP IPC DENIED\n") - 1);
        else if (sent == -AETHER_EINVAL) aether_write("AETHER DHCP IPC INVALID\n", sizeof("AETHER DHCP IPC INVALID\n") - 1);
        else if (sent == -AETHER_EPERM) aether_write("AETHER DHCP IPC PERMISSION\n", sizeof("AETHER DHCP IPC PERMISSION\n") - 1);
        else aether_write("AETHER DHCP IPC OTHER ERROR\n", sizeof("AETHER DHCP IPC OTHER ERROR\n") - 1);
        return -1;
    }
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
                             (uintptr_t)reply, sizeof(struct aether_router_result), (uintptr_t)&sender);
    if (n != sizeof(struct aether_router_result)) {
        aether_write("AETHER DHCP IPC REPLY SIZE FAILED\n", sizeof("AETHER DHCP IPC REPLY SIZE FAILED\n") - 1);
        return -1;
    }
    if (sender != service || reply[0] != AETHER_ROUTER_RESULT) {
        aether_write("AETHER DHCP IPC REPLY ID FAILED\n", sizeof("AETHER DHCP IPC REPLY ID FAILED\n") - 1);
        return -1;
    }
    return 0;
}
int aether_main(void) {
    uint64_t service = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&service,
                     sizeof(service), (uintptr_t)&sender) != sizeof(service) || !service)
        fail("AETHER DHCP CLIENT BOOTSTRAP FAILED\n", 37);
    uint8_t result[sizeof(struct aether_router_result)];
    bool preferred = false;
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    uint64_t dad_deadline = 0;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started < 1000) {
        if (query(service, AETHER_ROUTER_KIND_ADDRESS, 0, result))
            fail("AETHER DHCP ADDRESS QUERY FAILED\n", sizeof("AETHER DHCP ADDRESS QUERY FAILED\n") - 1);
        bool leased_address = result[1] == AETHER_ROUTER_OK &&
            result[4] == 0x20 && result[5] == 1 && result[19] == 0x42;
        if (leased_address && result[2] == AETHER_ADDRESS_PREFERRED) { preferred = true; break; }
        if (leased_address && result[2] == AETHER_ADDRESS_DUPLICATE)
            fail("AETHER DHCP ADDRESS DUPLICATE\n", sizeof("AETHER DHCP ADDRESS DUPLICATE\n") - 1);
        if (leased_address && !dad_deadline) dad_deadline =
            (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) + 200;
        if (dad_deadline && (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) >= dad_deadline) break;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    if (!preferred) {
        write_hex_state(result);
        fail("AETHER DHCP ADDRESS DAD TIMEOUT\n", sizeof("AETHER DHCP ADDRESS DAD TIMEOUT\n") - 1);
    }
    uint32_t initial_valid_seconds = read32(result + 20);
    if (query(service, AETHER_ROUTER_KIND_DNS, 0, result) || result[1] != AETHER_ROUTER_OK ||
        result[4] != 0x20 || result[5] != 1 || result[6] != 0x48 || result[19] != 0x53)
        fail("AETHER DHCP DNS CONFIG FAILED\n", 30);
    if (query(service, AETHER_ROUTER_KIND_SEARCH, 0, result) || result[1] != AETHER_ROUTER_OK ||
        result[3] != 8) fail("AETHER DHCP SEARCH CONFIG FAILED\n", 34);
    uint32_t generation = read32(result + 4);
    uint8_t request[8] = {AETHER_SEARCH_READ, 0, 0, 0,
        (uint8_t)(generation >> 24), (uint8_t)(generation >> 16),
        (uint8_t)(generation >> 8), (uint8_t)generation};
    uint8_t response[64];
    if (aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, sizeof(request)) != sizeof(request))
        fail("AETHER DHCP SEARCH READ FAILED\n", 32);
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
                             (uintptr_t)response, sizeof(response), (uintptr_t)&sender);
    static const char expected[] = "lan.test";
    if (sender != service || n != 4 + sizeof(expected) - 1 || response[0] != AETHER_SEARCH_READ_RESULT ||
        response[1] != AETHER_ROUTER_OK || response[2] || response[3])
        fail("AETHER DHCP SEARCH RESPONSE FAILED\n", 36);
    for (unsigned i = 0; i < sizeof(expected) - 1; ++i)
        if (response[4 + i] != (uint8_t)expected[i]) fail("AETHER DHCP SEARCH CONTENT FAILED\n", 35);
    aether_write("AETHER DHCP CLIENT PASS\n", 24);
    uint64_t renewal_watch_started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    uint64_t renewal_last_query = renewal_watch_started;
    bool renewal_reported = false;
    for (;;) {
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (!renewal_reported && now - renewal_watch_started >= 5000 &&
            now - renewal_last_query >= 100) {
            renewal_last_query = now;
            if (
            !query(service, AETHER_ROUTER_KIND_ADDRESS, 0, result) &&
            result[1] == AETHER_ROUTER_OK && result[2] == AETHER_ADDRESS_PREFERRED &&
                result[4] == 0x20 && result[5] == 1 &&
                (result[19] == 0x42 || result[19] == 0x43)) {
                uint32_t renewed_seconds = read32(result + 20);
                uint32_t renewal_floor = initial_valid_seconds > 10 ? initial_valid_seconds - 10 : initial_valid_seconds;
                if (renewed_seconds > renewal_floor) {
                    static const char renewed[] = "AETHER DHCP LEASE REFRESH PASS\n";
                    aether_write(renewed, sizeof(renewed) - 1);
                    renewal_reported = true;
                }
            }
        }
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    return 0;
}
