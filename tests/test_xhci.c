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

    puts("xHCI capability bounds, root-port status and port-255 edge passed");
    return 0;
}
