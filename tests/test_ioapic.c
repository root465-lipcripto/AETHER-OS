#include "ioapic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t regs[2][256], original[2][256];
static unsigned writes, fail_at;
static bool fail_persistently;
static struct aether_ioapic_state state;
static struct aether_acpi_topology topology;
static bool read_reg(void *ctx, unsigned c, unsigned reg, uint32_t *v) {
    (void)ctx;
    if (c >= 2 || reg >= 256) return false;
    *v = regs[c][reg]; return true;
}
static bool write_reg(void *ctx, unsigned c, unsigned reg, uint32_t v) {
    (void)ctx;
    if (++writes == fail_at || (fail_persistently && writes >= fail_at)) return false;
    if (c >= 2 || reg >= 256) return false;
    regs[c][reg] = v; return true;
}
static const struct aether_ioapic_access access = {0, read_reg, write_reg};
static void fixture(void) {
    memset(regs, 0, sizeof(regs)); memset(&topology, 0, sizeof(topology));
    topology.ioapic_count = 2;
    topology.ioapics[0].id = 2; topology.ioapics[0].gsi_base = 0;
    topology.ioapics[1].id = 3; topology.ioapics[1].gsi_base = 24;
    topology.override_count = 1;
    topology.overrides[0] = (struct aether_acpi_override){25, 0xf, 0, 1};
    for (unsigned c = 0; c < 2; ++c) {
        regs[c][0] = (c + 2u) << 24;
        regs[c][1] = (23u << 16) | 0x20u;
        for (unsigned pin = 0; pin < 24; ++pin) {
            regs[c][0x10 + 2 * pin] = AETHER_IOAPIC_MASK | (32 + pin);
            regs[c][0x11 + 2 * pin] = 0;
        }
    }
    /* An unmasked NMI must remain untouched. */
    regs[0][0x10 + 2 * 7] = 4u << 8;
    memcpy(original, regs, sizeof(regs));
    writes = 0; fail_at = 0; fail_persistently = false;
}
static uint32_t low(unsigned c, unsigned pin) { return regs[c][0x10 + 2 * pin]; }
int main(void) {
    fixture();
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_READY);
    assert(low(1, 1) == (33u | (1u << 13) | (1u << 15)));
    assert(regs[1][0x13] == (3u << 24));
    assert(low(0, 4) == 36 && low(0, 12) == 44);
    assert(low(0, 7) == (4u << 8) && (low(0, 2) & AETHER_IOAPIC_MASK));
    unsigned successful_writes = writes;
    for (unsigned failure = 1; failure <= successful_writes; ++failure) {
        fixture(); fail_at = failure;
        assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) ==
               AETHER_IOAPIC_UNAVAILABLE);
        assert(!memcmp(regs, original, sizeof(regs)));
    }
    fixture(); topology.overrides[0].flags = 2;
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_UNAVAILABLE);
    assert(writes == 0 && !memcmp(regs, original, sizeof(regs)));
    fixture(); topology.ioapics[1].gsi_base = 12;
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_UNAVAILABLE);
    assert(writes == 0);
    fixture(); topology.overrides[0].gsi = 4;
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_UNAVAILABLE);
    assert(writes == 0);
    fixture(); fail_at = 12;
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_UNAVAILABLE);
    assert(!memcmp(regs, original, sizeof(regs)));
    fixture(); fail_at = 12; fail_persistently = true;
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_RESTORE_FAILED);
    fixture(); regs[0][0x10 + 2 * 4] = (1u << 14);
    assert(aether_ioapic_configure(&topology, 3, true, true, &access, &state) == AETHER_IOAPIC_UNAVAILABLE);
    assert(writes == 0);
    puts("I/O APIC routing, overrides, bounds and rollback tests passed");
    return 0;
}
