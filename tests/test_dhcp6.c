#include "dhcp6.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "DHCPv6 test failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static void put24(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 16); p[1] = (uint8_t)(n >> 8); p[2] = (uint8_t)n; }
static void put32(uint8_t *p, unsigned n) { p[0] = (uint8_t)(n >> 24); p[1] = (uint8_t)(n >> 16); p[2] = (uint8_t)(n >> 8); p[3] = (uint8_t)n; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static size_t option(uint8_t *out, size_t offset, unsigned code, const uint8_t *value, size_t size) {
    put16(out + offset, code); put16(out + offset + 2, (unsigned)size);
    memcpy(out + offset + 4, value, size); return offset + 4 + size;
}
static size_t reply(uint8_t *out, uint8_t type, unsigned xid, const uint8_t mac[6],
                    unsigned iaid, const uint8_t *server, size_t server_length, bool with_ia) {
    uint8_t duid[10] = {0, 3, 0, 1}; memcpy(duid + 4, mac, 6);
    out[0] = type; put24(out + 1, xid); size_t n = 4;
    n = option(out, n, 1, duid, sizeof(duid));
    n = option(out, n, 2, server, server_length);
    if (with_ia) {
        uint8_t ia[40] = {0}; put32(ia, iaid);
        put16(ia + 12, 5); put16(ia + 14, 24);
        ia[16] = 0x20; ia[17] = 1; ia[31] = 0x42;
        put32(ia + 32, 1800); put32(ia + 36, 3600);
        n = option(out, n, 3, ia, sizeof(ia));
    }
    uint8_t dns[32] = {0x20, 1, 0x48, 0x60, [15] = 0x48,
                       0x20, 1, 0x48, 0x60, [31] = 0x49};
    n = option(out, n, 23, dns, sizeof(dns));
    const uint8_t domains[] = {3, 'l', 'a', 'n', 4, 't', 'e', 's', 't', 0,
                               4, 'd', 'e', 'v', 's', 0};
    return option(out, n, 24, domains, sizeof(domains));
}
static size_t find_option(const uint8_t *message, size_t length, unsigned wanted,
                          size_t *value_offset) {
    for (size_t n = 4; n + 4 <= length;) {
        size_t size = get16(message + n + 2);
        if (size > length - n - 4) return 0;
        if (get16(message + n) == wanted) { *value_offset = n + 4; return size; }
        n += 4 + size;
    }
    return 0;
}
static void set_ia_lifetimes(uint8_t *message, size_t length, unsigned t1, unsigned t2,
                             unsigned preferred, unsigned valid) {
    size_t value = 0;
    if (!find_option(message, length, 3, &value)) return;
    put32(message + value + 4, t1); put32(message + value + 8, t2);
    put32(message + value + 32, preferred); put32(message + value + 36, valid);
}
int main(void) {
    const uint8_t mac[6] = {2, 0, 0, 0, 0, 7};
    const uint8_t server[] = {0, 3, 0, 1, 2, 0, 0, 0, 0, 1};
    uint8_t message[512]; size_t offset = 0;
    size_t length = aether_dhcp6_solicit(mac, 0x123456, 0x10203040, 0, message, sizeof(message));
    CHECK(length > 4 && message[0] == 1 && message[1] == 0x12 && message[2] == 0x34 && message[3] == 0x56);
    CHECK(find_option(message, length, 1, &offset) == 10 && message[offset] == 0 && message[offset + 1] == 3);
    CHECK(find_option(message, length, 8, &offset) == 2 && get16(message + offset) == 0);
    CHECK(find_option(message, length, 3, &offset) == 12 && message[offset] == 0x10 && message[offset + 3] == 0x40);
    CHECK(find_option(message, length, 6, &offset) == 4 && get16(message + offset) == 23 && get16(message + offset + 2) == 24);
    CHECK(!aether_dhcp6_solicit(mac, 0x1000000, 1, 0, message, sizeof(message)));
    CHECK(!aether_dhcp6_solicit(mac, 1, 1, 0, message, 20));

    struct aether_dhcp6_offer offered = {.server_id_length = sizeof(server), .has_address = true,
                                         .preferred_seconds = 1800, .valid_seconds = 3600};
    memcpy(offered.server_id, server, sizeof(server));
    offered.address[0] = 0x20; offered.address[1] = 1; offered.address[15] = 0x42;
    length = aether_dhcp6_request(mac, 0x223344, 0x10203040, 0, &offered, message, sizeof(message));
    CHECK(length && message[0] == 3 && find_option(message, length, 2, &offset) == sizeof(server));
    CHECK(find_option(message, length, 3, &offset) == 40 && get16(message + offset + 12) == 5);
    offered.t1_seconds = 90; offered.t2_seconds = 180;
    length = aether_dhcp6_renew(mac, 0x323344, 0x10203040, 12, &offered, message, sizeof(message));
    CHECK(length && message[0] == 5 && find_option(message, length, 2, &offset) == sizeof(server));
    CHECK(find_option(message, length, 3, &offset) == 40 && get16(message + offset + 12) == 5);
    length = aether_dhcp6_rebind(mac, 0x423344, 0x10203040, 12, &offered, message, sizeof(message));
    CHECK(length && message[0] == 6 && !find_option(message, length, 2, &offset));
    CHECK(find_option(message, length, 3, &offset) == 40 && get16(message + offset + 12) == 5);
    length = aether_dhcp6_information_request(mac, 0xa1b2c3, 0, message, sizeof(message));
    CHECK(length && message[0] == 11 && !find_option(message, length, 3, &offset));
    CHECK(find_option(message, length, 6, &offset) == 8 && get16(message + offset + 4) == 26 &&
          get16(message + offset + 6) == 32);

    length = reply(message, 2, 0x123456, mac, 0x10203040, server, sizeof(server), true);
    struct aether_dhcp6_offer parsed_offer;
    CHECK(aether_dhcp6_parse_advertise(message, length, 0x123456, mac, 0x10203040, &parsed_offer));
    CHECK(parsed_offer.has_address && parsed_offer.address[15] == 0x42 &&
          parsed_offer.preferred_seconds == 1800 && parsed_offer.valid_seconds == 3600 &&
          parsed_offer.server_id_length == sizeof(server));
    CHECK(!aether_dhcp6_parse_advertise(message, length, 0x123457, mac, 0x10203040, &parsed_offer));
    CHECK(!aether_dhcp6_parse_advertise(message, length, 0x123456, mac, 0x10203041, &parsed_offer));
    uint8_t wrong_mac[6]; memcpy(wrong_mac, mac, sizeof(mac)); wrong_mac[5]++;
    CHECK(!aether_dhcp6_parse_advertise(message, length, 0x123456, wrong_mac, 0x10203040, &parsed_offer));
    CHECK(!aether_dhcp6_parse_advertise(message, length - 1, 0x123456, mac, 0x10203040, &parsed_offer));

    length = reply(message, 7, 0xabcdef, mac, 0x10203040, server, sizeof(server), true);
    struct aether_dhcp6_config config;
    CHECK(aether_dhcp6_parse_reply(message, length, 0xabcdef, mac, 0x10203040,
                                   server, sizeof(server), true, &config));
    CHECK(config.offer.has_address && config.dns_count == 2 &&
          config.dns[0][15] == 0x48 && config.dns[1][15] == 0x49 &&
          config.search_count == 2 && config.search_length[0] == 8 &&
          !strcmp(config.search[0], "lan.test") && !strcmp(config.search[1], "devs"));
    CHECK(!aether_dhcp6_parse_reply(message, length, 0xabcdef, mac, 0x10203040,
                                    server, sizeof(server) - 1, true, &config));
    CHECK(!aether_dhcp6_parse_reply(message, length, 0xabcdef, wrong_mac, 0x10203040,
                                    server, sizeof(server), true, &config));
    message[length - 1] = 0xff;
    CHECK(!aether_dhcp6_parse_reply(message, length, 0xabcdef, mac, 0x10203040,
                                    server, sizeof(server), true, &config));

    struct aether_dhcp6_client client;
    aether_dhcp6_client_start(&client, mac, 0x10203040, 0x010203, true, true, 1000);
    CHECK(client.phase == AETHER_DHCP6_SOLICITING);
    length = aether_dhcp6_client_tick(&client, mac, 1000, 1000, message, sizeof(message));
    CHECK(length && message[0] == 1 && client.next_transmission == 1100);
    CHECK(!aether_dhcp6_client_tick(&client, mac, 1099, 1000, message, sizeof(message)));
    length = reply(message, 2, 0x010203, mac, 0x10203040, server, sizeof(server), true);
    CHECK(aether_dhcp6_client_receive(&client, mac, message, length, 0x040506, 1100));
    CHECK(client.phase == AETHER_DHCP6_REQUESTING && client.transaction_id == 0x040506);
    length = aether_dhcp6_client_tick(&client, mac, 1100, 1000, message, sizeof(message));
    CHECK(length && message[0] == 3 && message[1] == 4 && message[2] == 5 && message[3] == 6);
    length = reply(message, 7, 0x040506, mac, 0x10203040, server, sizeof(server), true);
    set_ia_lifetimes(message, length, 2, 4, 8, 10);
    CHECK(aether_dhcp6_client_receive(&client, mac, message, length, 0x070809, 1101));
    CHECK(client.phase == AETHER_DHCP6_BOUND && client.config.dns_count == 2 &&
          client.config.offer.has_address && client.offer.t1_seconds == 2 &&
          client.offer.t2_seconds == 4 && client.renew_at == 1301 &&
          client.rebind_at == 1501 && client.lease_expires == 2101);
    length = aether_dhcp6_client_tick(&client, mac, 1301, 1000, message, sizeof(message));
    CHECK(length && message[0] == 5 && client.phase == AETHER_DHCP6_RENEWING);
    CHECK(find_option(message, length, 2, &offset) == sizeof(server));
    length = aether_dhcp6_client_tick(&client, mac, 1501, 1000, message, sizeof(message));
    CHECK(length && message[0] == 6 && client.phase == AETHER_DHCP6_REBINDING);
    CHECK(!find_option(message, length, 2, &offset));
    length = reply(message, 7, client.transaction_id, mac, 0x10203040,
                   (const uint8_t[]){0, 3, 0, 1, 2, 0, 0, 0, 0, 9}, sizeof(server), true);
    set_ia_lifetimes(message, length, 2, 4, 8, 10);
    CHECK(aether_dhcp6_client_receive(&client, mac, message, length, 0x0a0b0c, 1510));
    CHECK(client.phase == AETHER_DHCP6_BOUND && client.offer.server_id[9] == 9 &&
          client.renew_at == 1710 && client.rebind_at == 1910 && client.lease_expires == 2510);
    (void)aether_dhcp6_client_tick(&client, mac, 2510, 77, message, sizeof(message));
    CHECK(client.phase == AETHER_DHCP6_SOLICITING && !client.offer.has_address &&
          client.config.dns_count == 0 && message[0] == 1);

    aether_dhcp6_client_start(&client, mac, 0, 0x0a0b0c, false, true, 2000);
    length = aether_dhcp6_client_tick(&client, mac, 2000, 1000, message, sizeof(message));
    CHECK(length && message[0] == 11);
    length = reply(message, 7, 0x0a0b0c, mac, 0, server, sizeof(server), false);
    CHECK(aether_dhcp6_client_receive(&client, mac, message, length, 0x0d0e0f, 2001));
    CHECK(client.phase == AETHER_DHCP6_INFORMED && client.config.dns_count == 2 &&
          client.config.search_count == 2);
    puts("DHCPv6 message encoding, identity, lease and DNS option tests passed");
    return 0;
}
