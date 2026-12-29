#include "acpi.h"

#define TABLE_HEADER 36u
#define TABLE_LIMIT 65536u
#define ROOT_ENTRIES 256u
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }
static bool signature(const uint8_t *p, const char *s, size_t n) {
    for (size_t i = 0; i < n; ++i) if (p[i] != (uint8_t)s[i]) return false;
    return true;
}
static bool fetch(aether_acpi_read_fn read, void *ctx, uint64_t base, uint32_t offset,
                  void *out, size_t length) {
    if (base > UINT64_MAX - offset || length > UINT64_MAX - (base + offset)) return false;
    return read(ctx, base + offset, out, length);
}
static bool checksum(aether_acpi_read_fn read, void *ctx, uint64_t base, uint32_t length) {
    uint8_t block[64], sum = 0;
    for (uint32_t off = 0; off < length;) {
        size_t n = length - off;
        if (n > sizeof(block)) n = sizeof(block);
        if (!fetch(read, ctx, base, off, block, n)) return false;
        for (size_t i = 0; i < n; ++i) sum = (uint8_t)(sum + block[i]);
        off += (uint32_t)n;
    }
    return sum == 0;
}
static bool header(aether_acpi_read_fn read, void *ctx, uint64_t address,
                   uint8_t h[TABLE_HEADER], uint32_t *length) {
    if (!address || !read(ctx, address, h, TABLE_HEADER)) return false;
    *length = u32(h + 4);
    return *length >= TABLE_HEADER && *length <= TABLE_LIMIT && checksum(read, ctx, address, *length);
}
static bool madt(aether_acpi_read_fn read, void *ctx, uint64_t address, uint32_t length,
                 struct aether_acpi_topology *t) {
    uint8_t b[16];
    if (length < 44 || !fetch(read, ctx, address, 36, b, 8)) return false;
    t->lapic_address = u32(b); t->flags = u32(b + 4);
    bool override = false;
    for (uint32_t off = 44; off < length;) {
        if (length - off < 2 || !fetch(read, ctx, address, off, b, 2)) return false;
        uint8_t type = b[0], n = b[1];
        if (n < 2 || n > length - off) return false;
        unsigned need = type == 0 ? 8 : type == 1 ? 12 : type == 2 ? 10 :
                        type == 5 ? 12 : type == 9 ? 16 : 0;
        if (need && (n < need || !fetch(read, ctx, address, off, b, need))) return false;
        if (type == 0 || type == 9) {
            if (t->cpu_count == AETHER_ACPI_CPU_MAX) return false;
            struct aether_acpi_cpu c = type == 0
                ? (struct aether_acpi_cpu){b[2], b[3], u32(b + 4), false}
                : (struct aether_acpi_cpu){u32(b + 12), u32(b + 4), u32(b + 8), true};
            for (uint32_t i = 0; i < t->cpu_count; ++i)
                if (t->cpus[i].apic_id == c.apic_id || t->cpus[i].firmware_id == c.firmware_id)
                    return false;
            t->cpus[t->cpu_count++] = c;
        } else if (type == 1) {
            if (t->ioapic_count == AETHER_ACPI_IOAPIC_MAX) return false;
            t->ioapics[t->ioapic_count++] = (struct aether_acpi_ioapic){u32(b + 4), u32(b + 8), b[2]};
        } else if (type == 2) {
            if (t->override_count == AETHER_ACPI_OVERRIDE_MAX) return false;
            t->overrides[t->override_count++] = (struct aether_acpi_override){u32(b + 4), u16(b + 8), b[2], b[3]};
        } else if (type == 5) {
            if (override) return false;
            override = true; t->lapic_address = u64(b + 4);
        }
        off += n;
    }
    return t->lapic_address != 0 && t->cpu_count != 0;
}
static bool fadt_reset(aether_acpi_read_fn read, void *ctx, uint64_t address,
                       uint32_t length, struct aether_acpi_topology *t) {
    /* ACPI 2.0 FADT: Reset GAS at byte 116 and value at byte 128. */
    uint8_t fields[13];
    if (length < 129 || !fetch(read, ctx, address, 116, fields, sizeof(fields))) return true;
    uint64_t gas_address = u64(fields + 4);
    uint8_t space = fields[0], width = fields[1], offset = fields[2];
    uint8_t value = fields[12];
    if (!gas_address) return true;
    /* The kernel currently supports only an 8-bit System I/O reset register. */
    if (space != 1 || width != 8 || offset != 0 || gas_address > 0xffffu) return true;
    t->reset_address_space = space;
    t->reset_width = width;
    t->reset_offset = offset;
    t->reset_address = gas_address;
    t->reset_value = value;
    t->reset_supported = true;
    return true;
}
bool aether_acpi_discover(aether_acpi_read_fn read, void *ctx, uint64_t rsdp,
                          struct aether_acpi_topology *result) {
    uint8_t r[36], h[TABLE_HEADER], entry[8];
    if (!read || !result || !rsdp || !read(ctx, rsdp, r, 20) ||
        !signature(r, "RSD PTR ", 8) || !checksum(read, ctx, rsdp, 20)) return false;
    uint64_t root = u32(r + 16);
    unsigned width = 4;
    if (r[15] >= 2) {
        if (!read(ctx, rsdp, r, sizeof(r))) return false;
        uint32_t size = u32(r + 20);
        if (size < sizeof(r) || size > 4096 || !checksum(read, ctx, rsdp, size)) return false;
        if (u64(r + 24)) { root = u64(r + 24); width = 8; }
    }
    uint32_t length;
    if (!header(read, ctx, root, h, &length) ||
        !signature(h, width == 8 ? "XSDT" : "RSDT", 4) ||
        (length - TABLE_HEADER) % width || (length - TABLE_HEADER) / width > ROOT_ENTRIES) return false;
    struct aether_acpi_topology t = {0};
    bool have_madt = false;
    for (uint32_t off = TABLE_HEADER; off < length; off += width) {
        if (!fetch(read, ctx, root, off, entry, width)) return false;
        uint64_t address = width == 8 ? u64(entry) : u32(entry);
        uint32_t size;
        if (!address || !read(ctx, address, h, TABLE_HEADER)) return false;
        if (!signature(h, "APIC", 4) && !signature(h, "FACP", 4)) continue;
        if (!header(read, ctx, address, h, &size)) return false;
        if (signature(h, "APIC", 4)) {
            if (have_madt || !madt(read, ctx, address, size, &t)) return false;
            have_madt = true;
        } else if (!fadt_reset(read, ctx, address, size, &t)) return false;
    }
    if (!have_madt) return false;
    *result = t;
    return true;
}
