#include "dhcp4.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24); p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8); p[3] = (uint8_t)value;
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static size_t option(uint8_t *p, size_t at, uint8_t code, const uint8_t *value, uint8_t size) {
    p[at++] = code; p[at++] = size;
    for (unsigned i = 0; i < size; ++i) p[at++] = value[i];
    return at;
}
static size_t response(uint8_t *out, uint8_t type, uint32_t xid, const uint8_t mac[6],
                       const uint8_t address[4], const uint8_t server[4], bool parameters) {
    for (unsigned i = 0; i < AETHER_DHCP4_MESSAGE_MAX; ++i) out[i] = 0;
    out[0] = 2; out[1] = 1; out[2] = 6; put32(out + 4, xid);
    for (unsigned i = 0; i < 4; ++i) out[16 + i] = address[i];
    for (unsigned i = 0; i < 6; ++i) out[28 + i] = mac[i];
    out[236] = 99; out[237] = 130; out[238] = 83; out[239] = 99;
    size_t at = 240;
    at = option(out, at, 53, &type, 1);
    at = option(out, at, 54, server, 4);
    if (parameters) {
        const uint8_t mask[4] = {255, 255, 255, 0};
        const uint8_t router[4] = {192, 0, 2, 1};
        const uint8_t dns[8] = {192, 0, 2, 53, 1, 1, 1, 1};
        uint8_t time[4];
        at = option(out, at, 1, mask, 4);
        at = option(out, at, 3, router, 4);
        at = option(out, at, 6, dns, 8);
        put32(time, 100); at = option(out, at, 51, time, 4);
        put32(time, 40); at = option(out, at, 58, time, 4);
        put32(time, 80); at = option(out, at, 59, time, 4);
    }
    out[at++] = 255;
    return AETHER_DHCP4_MESSAGE_MAX;
}
static uint8_t option_value(const uint8_t *m, uint8_t wanted, uint8_t *value, uint8_t *size) {
    for (size_t at = 240; at < AETHER_DHCP4_MESSAGE_MAX;) {
        uint8_t code = m[at++];
        if (!code) continue;
        if (code == 255) break;
        uint8_t n = m[at++];
        if (code == wanted) {
            *size = n;
            for (unsigned i = 0; i < n; ++i) value[i] = m[at + i];
            return 1;
        }
        at += n;
    }
    return 0;
}

int main(void) {
    const uint8_t mac[6] = {0x52, 0x54, 0, 0x12, 0x34, 0x56};
    const uint8_t address[4] = {192, 0, 2, 40};
    const uint8_t server[4] = {192, 0, 2, 1};
    const uint8_t other_server[4] = {192, 0, 2, 2};
    struct aether_dhcp4_client client;
    uint8_t message[AETHER_DHCP4_MESSAGE_MAX], value[16], size;

    aether_dhcp4_start(&client, 0x12345678, 0);
    CHECK(client.phase == AETHER_DHCP4_DISCOVERING);
    CHECK(aether_dhcp4_client_tick(&client, mac, 0, 0x11111111,
                                   message, AETHER_DHCP4_MESSAGE_MAX - 1) == 0);
    size_t length = aether_dhcp4_client_tick(&client, mac, 0, 0x11111111, message, sizeof(message));
    CHECK(length == AETHER_DHCP4_MESSAGE_MAX && message[0] == 1 && message[1] == 1 && message[2] == 6);
    CHECK(get32(message + 4) == 0x12345678 && message[10] == 0x80 && message[11] == 0);
    CHECK(message[28] == mac[0] && message[33] == mac[5]);
    CHECK(option_value(message, 53, value, &size) && size == 1 && value[0] == 1);
    CHECK(aether_dhcp4_client_tick(&client, mac, 99, 0x11111111, message, sizeof(message)) == 0);
    CHECK(aether_dhcp4_client_tick(&client, mac, 100, 0x11111111, message, sizeof(message)) == length);

    length = response(message, 2, 0x12345678, mac, address, server, true);
    put32(message + 4, 0x87654321);
    CHECK(!aether_dhcp4_client_receive(&client, mac, message, length, 0x87654322, 110));
    put32(message + 4, 0x12345678);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x87654321, 110));
    CHECK(client.phase == AETHER_DHCP4_REQUESTING && client.offer.address[3] == 40);
    length = aether_dhcp4_client_tick(&client, mac, 110, 0x11111111, message, sizeof(message));
    CHECK(length && message[10] == 0x80 && message[11] == 0);
    CHECK(option_value(message, 53, value, &size) && value[0] == 3);
    CHECK(option_value(message, 50, value, &size) && size == 4 && value[3] == 40);
    CHECK(option_value(message, 54, value, &size) && size == 4 && value[3] == 1);

    length = response(message, 5, 0x12345678, mac, (const uint8_t[4]){192, 0, 2, 41}, server, true);
    CHECK(!aether_dhcp4_client_receive(&client, mac, message, length, 0x87654321, 115));
    CHECK(client.phase == AETHER_DHCP4_REQUESTING);
    length = response(message, 5, 0x12345678, mac, address, server, true);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x87654321, 120));
    CHECK(client.phase == AETHER_DHCP4_BOUND && client.config.lease_seconds == 100);
    CHECK(client.config.dns_count == 2 && client.config.router[3] == 1);
    CHECK(client.renew_at == 4120 && client.rebind_at == 8120 && client.lease_expires == 10120);
    CHECK(aether_dhcp4_client_tick(&client, mac, 120, 0x22222222,
                                   message, sizeof(message)) == 0);

    length = aether_dhcp4_client_tick(&client, mac, 4120, 0x22222222, message, sizeof(message));
    CHECK(length && client.phase == AETHER_DHCP4_RENEWING);
    CHECK(get32(message + 4) == 0x22222222);
    CHECK(message[10] == 0 && message[11] == 0);
    for (unsigned i = 0; i < 4; ++i) CHECK(message[12 + i] == address[i]);
    CHECK(!option_value(message, 50, value, &size) && !option_value(message, 54, value, &size));
    length = response(message, 5, 0x22222222, mac, address, other_server, true);
    CHECK(!aether_dhcp4_client_receive(&client, mac, message, length, 0x87654321, 4200));

    CHECK(aether_dhcp4_client_tick(&client, mac, 8120, 0x33333333, message, sizeof(message)) > 0);
    CHECK(client.phase == AETHER_DHCP4_REBINDING && message[10] == 0x80 && message[11] == 0);
    CHECK(get32(message + 4) == 0x33333333);
    length = response(message, 5, 0x33333333, mac, address, other_server, true);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x87654321, 8130));
    CHECK(client.phase == AETHER_DHCP4_BOUND && client.config.server[3] == 2);
    CHECK(aether_dhcp4_client_tick(&client, mac, client.lease_expires, 0x44444444,
                                   message, sizeof(message)) > 0);
    CHECK(client.phase == AETHER_DHCP4_DISCOVERING && client.transaction_id == 0x44444444);

    aether_dhcp4_start(&client, 0x55aa, 0);
    CHECK(aether_dhcp4_client_tick(&client, mac, 0, 0x123, message, sizeof(message)) > 0);
    length = response(message, 2, 0x55aa, mac, address, server, true);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x55ab, 1));
    CHECK(aether_dhcp4_client_tick(&client, mac, 1, 0x123, message, sizeof(message)) > 0);
    length = response(message, 6, 0x55aa, mac, (const uint8_t[4]){0}, server, false);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x55ab, 2));
    CHECK(client.phase == AETHER_DHCP4_DISCOVERING && client.transaction_id == 0x55ab);

    aether_dhcp4_start(&client, 9, 0);
    CHECK(aether_dhcp4_client_tick(&client, mac, 0, 0x123, message, sizeof(message)) > 0);
    length = response(message, 2, 9, mac, address, server, true);
    message[241] = 255; /* truncated option value must not advance the client */
    CHECK(!aether_dhcp4_client_receive(&client, mac, message, length, 10, 1));
    CHECK(client.phase == AETHER_DHCP4_DISCOVERING);

    aether_dhcp4_start(&client, 0xabcddcba, 0);
    CHECK(aether_dhcp4_client_tick(&client, mac, 0, 0x123, message, sizeof(message)) > 0);
    length = response(message, 2, 0xabcddcba, mac, address, server, true);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x123, 1));
    CHECK(aether_dhcp4_client_tick(&client, mac, 1, 0x123, message, sizeof(message)) > 0);
    length = response(message, 5, 0xabcddcba, mac, address, server, true);
    CHECK(aether_dhcp4_client_receive(&client, mac, message, length, 0x123, 2));
    aether_dhcp4_client_decline(&client, 10);
    CHECK(client.phase == AETHER_DHCP4_DECLINING);
    length = aether_dhcp4_client_tick(&client, mac, 10, 0xface0001, message, sizeof(message));
    CHECK(length == AETHER_DHCP4_MESSAGE_MAX && message[10] == 0x80);
    CHECK(option_value(message, 53, value, &size) && size == 1 && value[0] == 4);
    CHECK(option_value(message, 50, value, &size) && size == 4 && value[3] == address[3]);
    CHECK(option_value(message, 54, value, &size) && size == 4 && value[3] == server[3]);
    CHECK(aether_dhcp4_client_tick(&client, mac, 1009, 0xface0001, message, sizeof(message)) == 0);
    length = aether_dhcp4_client_tick(&client, mac, 1010, 0xface0001, message, sizeof(message));
    CHECK(length == AETHER_DHCP4_MESSAGE_MAX && client.phase == AETHER_DHCP4_DISCOVERING);
    CHECK(client.transaction_id == 0xface0001);
    CHECK(option_value(message, 53, value, &size) && value[0] == 1);

    puts("DHCPv4 encoding, validation, lease timers, conflict decline and reacquisition passed");
    return 0;
}
