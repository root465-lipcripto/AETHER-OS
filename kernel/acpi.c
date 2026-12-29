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
static bool aml_integer(const uint8_t *p, size_t length, size_t *cursor, uint64_t *value) {
    if (*cursor >= length) return false;
    uint8_t opcode = p[(*cursor)++];
    if (opcode == 0x00 || opcode == 0x01 || opcode == 0xff) {
        *value = opcode == 0x00 ? 0 : opcode == 0x01 ? 1 : UINT64_MAX;
        return true;
    }
    size_t bytes = opcode == 0x0a ? 1 : opcode == 0x0b ? 2 :
                   opcode == 0x0c ? 4 : opcode == 0x0e ? 8 : 0;
    if (!bytes || bytes > length - *cursor) return false;
    *value = 0;
    for (size_t i = 0; i < bytes; ++i)
        *value |= (uint64_t)p[*cursor + i] << (i * 8u);
    *cursor += bytes;
    return true;
}
static bool s5_package(aether_acpi_read_fn read, void *ctx, uint64_t address,
                       uint32_t dsdt_length, uint32_t offset,
                       bool hw_reduced, uint8_t *type_a, uint8_t *type_b) {
    uint8_t bytes[32];
    if (offset > dsdt_length || dsdt_length - offset < 3u) return false;
    size_t available = dsdt_length - offset;
    if (available > sizeof(bytes)) available = sizeof(bytes);
    if (!fetch(read, ctx, address, offset, bytes, available) || bytes[0] != 0x12)
        return false;
    uint8_t lead = bytes[1];
    unsigned follow = lead >> 6;
    if (follow > 3 || 2u + follow >= available) return false;
    uint32_t package_length = follow ? lead & 0x0fu : lead & 0x3fu;
    for (unsigned i = 0; i < follow; ++i)
        package_length |= (uint32_t)bytes[2 + i] << (4u + 8u * i);
    size_t cursor = 2u + follow;
    if (package_length < cursor + 1u || bytes[cursor++] < (hw_reduced ? 1u : 2u))
        return false;
    uint64_t a, b = 0;
    if (!aml_integer(bytes, available, &cursor, &a) || a > 7 ||
        (!hw_reduced && (!aml_integer(bytes, available, &cursor, &b) || b > 7)) ||
        package_length < cursor - 1u) return false;
    *type_a = (uint8_t)a;
    *type_b = (uint8_t)b;
    return true;
}
static bool dsdt_s5(aether_acpi_read_fn read, void *ctx, uint64_t address,
                    bool hw_reduced, uint8_t *type_a, uint8_t *type_b) {
    uint8_t h[TABLE_HEADER], chunk[263];
    uint32_t length;
    if (!header(read, ctx, address, h, &length) || !signature(h, "DSDT", 4) ||
        length < TABLE_HEADER + 7u) return false;
    static const uint8_t rooted_name[5] = {'_', 'S', '5', '_', 0};
    uint32_t offset = TABLE_HEADER;
    size_t carry = 0;
    bool found = false;
    while (offset < length) {
        size_t take = length - offset;
        if (take > 256) take = 256;
        if (!fetch(read, ctx, address, offset, chunk + carry, take)) return false;
        size_t available = carry + take;
        uint32_t base = offset - (uint32_t)carry;
        for (size_t i = 0; i + 6u <= available; ++i) {
            if (chunk[i] != 0x08) continue;
            size_t name_offset = chunk[i + 1] == 0x5c ? 2u : 1u;
            size_t package_offset_in_chunk = i + name_offset + 4u;
            if (package_offset_in_chunk >= available || chunk[package_offset_in_chunk] != 0x12)
                continue;
            bool match = true;
            for (size_t j = 0; j < 4; ++j)
                if (chunk[i + name_offset + j] != rooted_name[j]) { match = false; break; }
            if (!match) continue;
            uint8_t a, b;
            uint32_t package_offset = base + (uint32_t)package_offset_in_chunk;
            if (!s5_package(read, ctx, address, length, package_offset,
                            hw_reduced, &a, &b)) continue;
            if (found) return false;
            found = true;
            *type_a = a;
            *type_b = b;
        }
        carry = available < 6 ? available : 6;
        for (size_t i = 0; i < carry; ++i) chunk[i] = chunk[available - carry + i];
        offset += (uint32_t)take;
    }
    return found;
}
static bool pm_control_gas(aether_acpi_read_fn read, void *ctx, uint64_t fadt,
                           uint32_t length, uint32_t gas_offset, uint16_t *port) {
    uint8_t gas[12];
    if (length < gas_offset + sizeof(gas) ||
        !fetch(read, ctx, fadt, gas_offset, gas, sizeof(gas))) return false;
    uint64_t address = u64(gas + 4);
    if (!address) return false;
    if (gas[0] != 1 || gas[1] != 16 || gas[2] != 0 || address > 0xfffeu)
        return false;
    *port = (uint16_t)address;
    return true;
}
static bool sleep_control_gas(aether_acpi_read_fn read, void *ctx, uint64_t fadt,
                              uint32_t length, uint8_t *space, uint16_t *port) {
    uint8_t gas[12];
    if (length < 256u || !fetch(read, ctx, fadt, 244u, gas, sizeof(gas))) return false;
    uint64_t address = u64(gas + 4);
    if (!address || gas[1] != 8 || gas[2] != 0 || gas[3] > 1 ||
        gas[0] != 1 || address > 0xffffu) return false;
    *space = gas[0];
    *port = (uint16_t)address;
    return true;
}
static void fadt_shutdown(aether_acpi_read_fn read, void *ctx, uint64_t address,
                          uint32_t length, struct aether_acpi_topology *t) {
    uint8_t fields[52];
    if (length < 116 || !fetch(read, ctx, address, 64, fields, 52)) return;
    uint32_t flags = u32(fields + 48);
    bool hw_reduced = (flags & (1u << 20)) != 0;
    uint8_t legacy_dsdt[4];
    if (!fetch(read, ctx, address, 40, legacy_dsdt, sizeof(legacy_dsdt))) return;
    uint64_t dsdt = 0;
    if (length >= 148) {
        uint8_t extended_dsdt[8];
        if (!fetch(read, ctx, address, 140, extended_dsdt, sizeof(extended_dsdt))) return;
        dsdt = u64(extended_dsdt);
    }
    if (!dsdt) dsdt = u32(legacy_dsdt);
    if (!dsdt) return;
    t->dsdt_address = dsdt;
    uint8_t s5a, s5b;
    if (!dsdt_s5(read, ctx, dsdt, hw_reduced, &s5a, &s5b)) return;
    t->s5_type_a = s5a;
    t->s5_type_b = s5b;
    if (hw_reduced) {
        uint8_t space;
        uint16_t port;
        if (!sleep_control_gas(read, ctx, address, length, &space, &port)) return;
        t->sleep_control_space = space;
        t->sleep_control_address = port;
        t->shutdown_hw_reduced = true;
        t->shutdown_supported = true;
        return;
    }
    uint8_t control_length = fields[25]; /* FADT offset 89. */
    if (control_length < 2) return;

    uint16_t pm1a = 0, pm1b = 0;
    bool have_pm1a = length >= 184 &&
        pm_control_gas(read, ctx, address, length, 172, &pm1a);
    bool have_pm1b = length >= 196 &&
        pm_control_gas(read, ctx, address, length, 184, &pm1b);
    if (!have_pm1a) {
        pm1a = (uint16_t)u32(fields);
        have_pm1a = pm1a != 0 && pm1a <= 0xfffeu;
    }
    if (!have_pm1b) {
        uint32_t legacy_pm1b = u32(fields + 4);
        if (legacy_pm1b <= 0xfffeu) pm1b = (uint16_t)legacy_pm1b;
    }
    if (!have_pm1a) return;
    t->pm1a_control_address = pm1a;
    t->pm1b_control_address = pm1b;
    t->pm1_control_length = control_length;
    t->shutdown_supported = true;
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
        } else {
            if (!fadt_reset(read, ctx, address, size, &t)) return false;
            fadt_shutdown(read, ctx, address, size, &t);
        }
    }
    if (!have_madt) return false;
    *result = t;
    return true;
}
