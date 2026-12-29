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
    uint8_t bar[512] = {0};
    struct aether_xhci_capabilities caps;
    bar[0] = 0x40;
    bar[2] = 0x10; bar[3] = 1;
    put32(bar, 4, 8u | 4u << 8 | 8u << 24);
    put32(bar, 0x14, 0x80);
    put32(bar, 0x18, 0x100);
    assert(aether_xhci_parse_capabilities(bar, sizeof(bar), &caps));
    assert(caps.version == 0x0110 && caps.max_slots == 8 &&
           caps.max_interrupters == 4 && caps.max_ports == 8 &&
           caps.operational_offset == 0x40 && caps.doorbell_offset == 0x80 &&
           caps.runtime_offset == 0x100);

    assert(!aether_xhci_parse_capabilities(bar, 0x1f, &caps));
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

    puts("xHCI capability register bounds and layout passed");
    return 0;
}
