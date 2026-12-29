#include "acpi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t memory[4096];
static bool read_memory(void *ctx, uint64_t address, void *out, size_t length) {
    (void)ctx;
    if (address > sizeof(memory) || length > sizeof(memory) - address) return false;
    memcpy(out, memory + address, length);
    return true;
}
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static void sum(uint8_t *p, size_t n, size_t field) {
    uint8_t s = 0; p[field] = 0;
    for (size_t i = 0; i < n; ++i) s = (uint8_t)(s + p[i]);
    p[field] = (uint8_t)(0u - s);
}
static void table(uint8_t *p, const char *sig, uint32_t length) {
    memcpy(p, sig, 4); put32(p + 4, length); p[8] = 1; sum(p, length, 9);
}
static void fixture(void) {
    memset(memory, 0, sizeof(memory));
    uint8_t *r = memory + 0x100, *root = memory + 0x200, *m = memory + 0x300;
    uint8_t *fadt = memory + 0x500, *dsdt = memory + 0x600;
    memcpy(r, "RSD PTR ", 8); r[15] = 2; put32(r + 16, 0x400);
    put32(r + 20, 36); put64(r + 24, 0x200); sum(r, 20, 8); sum(r, 36, 32);
    put64(root + 36, 0x300); put64(root + 44, 0x500); table(root, "XSDT", 52);
    put32(m + 36, 0xfee00000); put32(m + 40, 1);
    uint8_t *e = m + 44;
    e[0] = 0; e[1] = 8; e[2] = 1; e[3] = 2; put32(e + 4, 1); e += 8;
    e[0] = 1; e[1] = 12; e[2] = 3; put32(e + 4, 0xfec00000); put32(e + 8, 0); e += 12;
    e[0] = 2; e[1] = 10; e[3] = 9; put32(e + 4, 9); put16(e + 8, 0xd); e += 10;
    e[0] = 5; e[1] = 12; put64(e + 4, 0x1234fee00000ULL); e += 12;
    e[0] = 9; e[1] = 16; put32(e + 4, 0x123); put32(e + 8, 1); put32(e + 12, 5); e += 16;
    e[0] = 99; e[1] = 3; e += 3;
    table(m, "APIC", (uint32_t)(e - m));
    table(fadt, "FACP", 196);
    fadt[116] = 1; fadt[117] = 8; put64(fadt + 120, 0xcf9); fadt[128] = 6;
    put32(fadt + 40, 0x600); put32(fadt + 64, 0x604); fadt[89] = 2;
    static const uint8_t s5[] = {0x08, 0x5c, '_', 'S', '5', '_',
                                 0x12, 0x06, 0x02, 0x0a, 0x05, 0x0a, 0x05};
    memcpy(dsdt + 36, s5, sizeof(s5));
    table(dsdt, "DSDT", 36u + sizeof(s5));
    sum(fadt, 196, 9);
    put32(memory + 0x400 + 36, 0x300); put32(memory + 0x400 + 40, 0x500);
    table(memory + 0x400, "RSDT", 44);
}
static void fix_madt(void) {
    uint8_t *m = memory + 0x300;
    size_t length = (size_t)m[4] | (size_t)m[5] << 8;
    sum(m, length, 9);
}
int main(void) {
    struct aether_acpi_topology t;
    fixture();
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t));
    assert(t.cpu_count == 2 && t.cpus[0].apic_id == 2 && t.cpus[1].x2apic &&
           t.cpus[1].apic_id == 0x123 && t.lapic_address == 0x1234fee00000ULL);
    assert(t.ioapic_count == 1 && t.ioapics[0].address == 0xfec00000 &&
           t.override_count == 1 && t.overrides[0].source == 9 && t.overrides[0].flags == 0xd);
    assert(t.reset_supported && t.reset_address_space == 1 && t.reset_width == 8 &&
           t.reset_offset == 0 && t.reset_address == 0xcf9 && t.reset_value == 6);
    assert(t.shutdown_supported && t.pm1a_control_address == 0x604 &&
           t.pm1b_control_address == 0 && t.pm1_control_length == 2 &&
           t.s5_type_a == 5 && t.s5_type_b == 5);
    fixture();
    uint8_t *dsdt = memory + 0x600;
    memmove(dsdt + 37, dsdt + 38, 11);
    put32(dsdt + 4, 48);
    sum(dsdt, 48, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) &&
           t.shutdown_supported && t.s5_type_a == 5 && t.s5_type_b == 5);
    fixture();
    uint8_t *fadt = memory + 0x500;
    put32(fadt + 40, 0x700); put64(fadt + 140, 0x600);
    put32(fadt + 64, 0x700); put32(fadt + 68, 0x700);
    fadt[172] = 1; fadt[173] = 16; put64(fadt + 176, 0x604);
    fadt[184] = 1; fadt[185] = 16; put64(fadt + 188, 0x608);
    sum(fadt, 196, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && t.shutdown_supported &&
           t.dsdt_address == 0x600 && t.pm1a_control_address == 0x604 &&
           t.pm1b_control_address == 0x608);
    /* ACPI 1.0 RSDT fallback. */
    memory[0x100 + 15] = 0; sum(memory + 0x100, 20, 8);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); memory[0x100 + 32] ^= 1;
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); memory[0x200 + 9] ^= 1;
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); memory[0x300 + 9] ^= 1;
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); memory[0x300 + 45] = 0; fix_madt();
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); memory[0x300 + 45] = 255; fix_madt();
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture();
    /* Give the x2APIC the same ID as the first local APIC. */
    put32(memory + 0x300 + 44 + 8 + 12 + 10 + 12 + 4, 2);
    fix_madt();
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); put64(memory + 0x200 + 36, UINT64_MAX); sum(memory + 0x200, 44, 9);
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    fixture(); put32(memory + 0x300 + 4, 65537);
    assert(!aether_acpi_discover(read_memory, 0, 0x100, &t));
    assert(!aether_acpi_discover(read_memory, 0, UINT64_MAX, &t));
    fixture(); memory[0x500 + 116] = 0; sum(memory + 0x500, 196, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.reset_supported);
    fixture(); memory[0x500 + 117] = 32; sum(memory + 0x500, 196, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.reset_supported);
    fixture(); memory[0x600 + 36 + 10] = 8; sum(memory + 0x600, 49, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.shutdown_supported);
    fixture(); memory[0x500 + 89] = 1; sum(memory + 0x500, 196, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.shutdown_supported);
    fixture(); put32(memory + 0x500 + 112, 1u << 20); sum(memory + 0x500, 196, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.shutdown_supported);
    fixture();
    uint8_t *reduced_fadt = memory + 0x500;
    uint8_t *reduced_dsdt = memory + 0x800;
    table(reduced_fadt, "FACP", 268);
    put32(reduced_fadt + 40, 0x800); put64(reduced_fadt + 140, 0x800);
    put32(reduced_fadt + 112, 1u << 20);
    reduced_fadt[244] = 1; reduced_fadt[245] = 8; reduced_fadt[247] = 1;
    put64(reduced_fadt + 248, 0x700);
    static const uint8_t reduced_s5[] = {0x08, 0x5c, '_', 'S', '5', '_',
                                         0x12, 0x04, 0x01, 0x0a, 0x05};
    memcpy(reduced_dsdt + 36, reduced_s5, sizeof(reduced_s5));
    table(reduced_dsdt, "DSDT", 36u + sizeof(reduced_s5));
    sum(reduced_fadt, 268, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) &&
           t.shutdown_supported && t.shutdown_hw_reduced && t.sleep_control_space == 1 &&
           t.sleep_control_address == 0x700 && t.s5_type_a == 5 && t.s5_type_b == 0);
    reduced_fadt[244] = 0; sum(reduced_fadt, 268, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.shutdown_supported);
    reduced_fadt[244] = 1; reduced_fadt[245] = 16; sum(reduced_fadt, 268, 9);
    assert(aether_acpi_discover(read_memory, 0, 0x100, &t) && !t.shutdown_supported);
    puts("ACPI discovery, MADT, FADT reset and S5 control parsing passed");
    return 0;
}
