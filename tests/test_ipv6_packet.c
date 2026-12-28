#include "net_packet.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "IPv6 test failed at line %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

int test_ipv6_cases(void) {
    uint8_t bytes[40 + 9 * 8 + 16] = {0};
    struct aether_ethernet_frame frame = {0};
    struct aether_ipv6_packet packet;
    frame.type = AETHER_ETHERNET_TYPE_IPV6;
    frame.payload = bytes;
    frame.payload_length = sizeof(bytes);
    bytes[0] = 0x60;
    bytes[5] = 4;
    bytes[6] = 17;
    bytes[7] = 32;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.next_header == 17 && packet.upper_layer_available &&
          packet.payload == bytes + 40 && packet.payload_length == 4);
    CHECK(!aether_ipv6_parse(NULL, &packet));
    CHECK(!aether_ipv6_parse(&frame, NULL));
    frame.type = AETHER_ETHERNET_TYPE_IPV4;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    frame.type = AETHER_ETHERNET_TYPE_IPV6;
    frame.payload_length = 39;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    frame.payload_length = 43;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    frame.payload_length = sizeof(bytes);
    bytes[0] = 0x40;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[0] = 0x60;

    bytes[5] = 0;
    bytes[6] = 59;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(!packet.upper_layer_available && packet.payload_length == 0);
    bytes[6] = 0;
    CHECK(!aether_ipv6_parse(&frame, &packet));

    memset(bytes + 40, 0, sizeof(bytes) - 40);
    bytes[5] = 16;
    bytes[6] = 0;
    bytes[40] = 60;
    bytes[48] = 17;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.extension_count == 2 && packet.next_header == 17 &&
          packet.payload_length == 0);
    bytes[42] = 1;
    bytes[43] = 7;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[43] = 4;
    CHECK(aether_ipv6_parse(&frame, &packet));
    bytes[40] = 0;
    CHECK(!aether_ipv6_parse(&frame, &packet));

    memset(bytes + 40, 0, sizeof(bytes) - 40);
    bytes[6] = 60;
    bytes[5] = 72;
    for (size_t i = 0; i < 9; ++i) bytes[40 + i * 8] = i == 8 ? 17 : 60;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[5] = 64;
    bytes[40 + 7 * 8] = 17;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.extension_count == AETHER_IPV6_MAX_EXTENSIONS);

    memset(bytes + 40, 0, sizeof(bytes) - 40);
    bytes[6] = 44;
    bytes[5] = 16;
    bytes[40] = 17;
    bytes[43] = 1;
    bytes[47] = 42;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.fragmented && packet.more_fragments && packet.fragment_id == 42 &&
          !packet.upper_layer_available && packet.payload_length == 8);
    bytes[43] = 2;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[43] = 1;
    bytes[5] = 15;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[5] = 16;
    bytes[42] = 0xff;
    bytes[43] = 0xf9;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[42] = 0;
    bytes[43] = 8;
    bytes[40] = 44;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.fragment_offset == 1 && packet.next_header == 44 &&
          !packet.upper_layer_available);
    bytes[43] = 0;
    CHECK(!aether_ipv6_parse(&frame, &packet));
    bytes[40] = 17;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(packet.fragmented && packet.upper_layer_available);

    bytes[6] = 43;
    bytes[40] = 17;
    bytes[43] = 1;
    CHECK(aether_ipv6_parse(&frame, &packet));
    CHECK(!packet.upper_layer_available);
    bytes[43] = 0;
    CHECK(aether_ipv6_parse(&frame, &packet) && packet.upper_layer_available);
    bytes[6] = 50;
    CHECK(aether_ipv6_parse(&frame, &packet) && !packet.upper_layer_available);
    bytes[6] = 51;
    CHECK(aether_ipv6_parse(&frame, &packet) && !packet.upper_layer_available);
    return 0;
}
