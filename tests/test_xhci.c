#include "xhci.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put32(uint8_t *p, unsigned offset, uint32_t value) {
    p[offset] = (uint8_t)value;
    p[offset + 1u] = (uint8_t)(value >> 8);
    p[offset + 2u] = (uint8_t)(value >> 16);
    p[offset + 3u] = (uint8_t)(value >> 24);
}

int main(void) {
    uint8_t bar[2048] = {0};
    struct aether_xhci_capabilities caps;
    bar[0] = 0x40;
    bar[2] = 0x10; bar[3] = 1;
    put32(bar, 4, 8u | 4u << 8 | 8u << 24);
    put32(bar, 0x14, 0x80);
    put32(bar, 0x18, 0x100);
    put32(bar, 0x14, 0x440);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x14, 0x80);
    put32(bar, 0x18, 0x440);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x18, 0x100);
    assert(aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    assert(caps.version == 0x0110 && caps.max_slots == 8 &&
           caps.max_interrupters == 4 && caps.max_ports == 8 &&
           caps.operational_offset == 0x40 && caps.doorbell_offset == 0x80 &&
           caps.runtime_offset == 0x100 && caps.ports_offset == 0x440);

    struct aether_xhci_port_status port;
    put32(bar, 0x440, (1u << 10) | 1u | 2u);
    assert(aether_xhci_read_port(bar, sizeof(bar), &caps, 1, &port));
    assert(port.connected && port.enabled && !port.overcurrent && port.speed == 1);
    put32(bar, 0x440 + 7u * 0x10u, (4u << 10) | 1u | 8u);
    assert(aether_xhci_read_port(bar, sizeof(bar), &caps, 8, &port));
    assert(port.connected && !port.enabled && port.overcurrent && port.speed == 4);
    assert(!aether_xhci_read_port(bar, sizeof(bar), &caps, 0, &port));
    assert(!aether_xhci_read_port(bar, sizeof(bar), &caps, 9, &port));
    assert(!aether_xhci_read_port(bar, 0x440, &caps, 1, &port));
    assert(!aether_xhci_read_port(bar, sizeof(bar), &caps, 1, 0));

    uint8_t large_bar[0x2000] = {0};
    large_bar[0] = 0x40;
    large_bar[2] = 0x10; large_bar[3] = 1;
    put32(large_bar, 4, 1u | 1u << 8 | 255u << 24);
    put32(large_bar, 0x14, 0x1800);
    put32(large_bar, 0x18, 0x1700);
    assert(aether_xhci_parse_capabilities(large_bar, sizeof(large_bar), &caps));
    put32(large_bar, 0x40 + 0x400 + 254u * 0x10u, 3u | 2u << 10);
    assert(aether_xhci_read_port(large_bar, sizeof(large_bar), &caps, 255, &port));
    assert(port.connected && port.enabled && port.speed == 2);

    assert(!aether_xhci_parse_capabilities(bar, 0x1f, &caps));
    assert(!aether_xhci_parse_capabilities(bar, 0x4bfu, &caps));
    bar[0] = 0x41;
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    bar[0] = 0x40;
    put32(bar, 0x14, 0xfffffffcu);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x14, 0x80);
    put32(bar, 0x18, 0x80);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x18, 0x100);
    put32(bar, 0x14, 0x40);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x14, 0x80);
    put32(bar, 0x18, 0xffffffe0u);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0x18, 0x100);
    put32(bar, 4, 0);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 4, 8u | 4u << 8 | 8u << 24);
    put32(bar, 0, 0x00940040u);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    put32(bar, 0, 0x01100040u);
    assert(!aether_xhci_parse_capabilities(bar, sizeof(bar), 0));
    assert(!aether_xhci_parse_capabilities(bar + 1, sizeof(bar) - 1u, &caps));

    static const uint8_t boot_keyboard[] = {
        9, 2, 34, 0, 1, 2, 0, 0x80, 50,
        9, 4, 3, 0, 1, 3, 1, 1, 0,
        9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0,
        7, 5, 0x81, 3, 8, 0, 10,
    };
    struct aether_xhci_hid_interface hid;
    assert(aether_xhci_find_boot_hid(boot_keyboard, sizeof(boot_keyboard), &hid));
    assert(hid.configuration_value == 2 && hid.interface_number == 3 &&
           hid.protocol == 1 && hid.endpoint_address == 0x81 &&
           hid.max_packet_size == 8 && hid.interval == 10);
    uint8_t boot_mouse[sizeof(boot_keyboard)];
    memcpy(boot_mouse, boot_keyboard, sizeof(boot_mouse));
    boot_mouse[16] = 2;
    boot_mouse[29] = 0x82;
    boot_mouse[31] = 3;
    boot_mouse[33] = 4;
    assert(aether_xhci_find_boot_hid(boot_mouse, sizeof(boot_mouse), &hid));
    assert(hid.protocol == 2 && hid.endpoint_address == 0x82 &&
           hid.max_packet_size == 3 && hid.interval == 4);
    uint8_t endpoint_dci = 0, endpoint_interval = 0;
    hid = (struct aether_xhci_hid_interface) {
        .protocol = 1, .endpoint_address = 0x81,
        .max_packet_size = 8, .interval = 10,
    };
    assert(aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                &endpoint_interval));
    assert(endpoint_dci == 3u && endpoint_interval == 6u);
    hid.max_packet_size = 9;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.max_packet_size = 8;
    hid.interval = 9;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.interval = 10;
    for (uint8_t speed = 1; speed <= 4u; ++speed) {
        hid.max_packet_size = speed == 1u ? 64u :
                              speed == 2u ? 8u : 1024u;
        assert(aether_xhci_hid_endpoint_parameters(speed, &hid, &endpoint_dci,
                                                    &endpoint_interval));
    }
    hid.max_packet_size = 65;
    assert(!aether_xhci_hid_endpoint_parameters(1u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.max_packet_size = 7;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid = (struct aether_xhci_hid_interface) {
        .protocol = 2, .endpoint_address = 0x81,
        .max_packet_size = 3, .interval = 10,
    };
    assert(aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                &endpoint_interval));
    hid.max_packet_size = 2;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.max_packet_size = 8;
    hid.interval = 9;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.protocol = 3;
    hid.interval = 10;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.protocol = 2;
    hid.max_packet_size = 1025;
    assert(!aether_xhci_hid_endpoint_parameters(4u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.max_packet_size = 8;
    hid.endpoint_address = 1;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.endpoint_address = 0x80;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.endpoint_address = 0x91;
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    hid.endpoint_address = 0x81;
    assert(!aether_xhci_hid_endpoint_parameters(5u, &hid, &endpoint_dci,
                                                 &endpoint_interval));
    assert(!aether_xhci_hid_endpoint_parameters(2u, &hid, 0,
                                                 &endpoint_interval));
    uint8_t interval_field = 0xffu;
    for (uint16_t interval = 1; interval <= 255u; ++interval) {
        uint16_t microframes = interval * 8u;
        uint8_t expected = 0;
        while (microframes > 1u) {
            microframes >>= 1;
            ++expected;
        }
        assert(aether_xhci_encode_interrupt_interval(1u, (uint8_t)interval,
                                                     &interval_field));
        assert(interval_field == expected);
        if (interval < 10u) {
            assert(!aether_xhci_encode_interrupt_interval(
                2u, (uint8_t)interval, &interval_field));
        } else {
            assert(aether_xhci_encode_interrupt_interval(
                2u, (uint8_t)interval, &interval_field));
            assert(interval_field == expected);
        }
    }
    for (uint8_t interval = 1; interval <= 16u; ++interval) {
        assert(aether_xhci_encode_interrupt_interval(3u, interval,
                                                     &interval_field));
        assert(interval_field == interval - 1u);
        assert(aether_xhci_encode_interrupt_interval(4u, interval,
                                                     &interval_field));
        assert(interval_field == interval - 1u);
    }
    assert(aether_xhci_encode_interrupt_interval(1u, 1u, &interval_field) &&
           interval_field == 3u);
    assert(aether_xhci_encode_interrupt_interval(1u, 10u, &interval_field) &&
           interval_field == 6u);
    assert(!aether_xhci_encode_interrupt_interval(2u, 9u, &interval_field));
    assert(aether_xhci_encode_interrupt_interval(2u, 10u, &interval_field) &&
           interval_field == 6u);
    assert(aether_xhci_encode_interrupt_interval(2u, 255u, &interval_field) &&
           interval_field == 10u);
    assert(aether_xhci_encode_interrupt_interval(3u, 1u, &interval_field) &&
           interval_field == 0u);
    assert(aether_xhci_encode_interrupt_interval(4u, 16u, &interval_field) &&
           interval_field == 15u);
    assert(!aether_xhci_encode_interrupt_interval(0u, 1u, &interval_field));
    assert(!aether_xhci_encode_interrupt_interval(1u, 0u, &interval_field));
    assert(!aether_xhci_encode_interrupt_interval(3u, 17u, &interval_field));
    assert(!aether_xhci_encode_interrupt_interval(5u, 1u, &interval_field));
    assert(!aether_xhci_encode_interrupt_interval(1u, 1u, 0));
    assert(!aether_xhci_find_boot_hid(boot_keyboard, sizeof(boot_keyboard) - 1u, &hid));
    uint8_t malformed_hid[sizeof(boot_keyboard)];
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[2] = 35;
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[33] = 0;
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[29] = 1; /* OUT endpoints are not boot input endpoints. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[30] = 2; /* Bulk endpoints are not HID interrupt input. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[31] = 0;
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[31] = 3;
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[29] = 0x80; /* Endpoint zero is reserved for control. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[5] = 0;
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[18] = 5; /* HID descriptor is too short for its report entry. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[24] = 0x23; /* No Report descriptor is advertised. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));
    memcpy(malformed_hid, boot_keyboard, sizeof(malformed_hid));
    malformed_hid[27] = 6; /* Endpoint record claims bytes past total length. */
    assert(!aether_xhci_find_boot_hid(malformed_hid, sizeof(malformed_hid), &hid));

    puts("xHCI capability bounds, root-port status, HID boot interfaces and port-255 edge passed");
    return 0;
}
