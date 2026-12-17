#include "cpu.h"

static void word(char *out, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) out[i] = (char)(value >> (i * 8u));
}
static bool equal(const char *a, const char *b, unsigned count) {
    for (unsigned i = 0; i < count; ++i) if (a[i] != b[i]) return false;
    return true;
}
static void native_read(void *context, uint32_t leaf, uint32_t subleaf,
                        struct aether_cpuid_regs *out) {
    (void)context;
    __asm__ volatile("cpuid" : "=a"(out->eax), "=b"(out->ebx),
                     "=c"(out->ecx), "=d"(out->edx) : "a"(leaf), "c"(subleaf));
}
static bool extended_topology(aether_cpuid_read read, void *ctx, uint32_t leaf,
                               struct aether_cpu_info *out) {
    struct aether_cpuid_regs r;
    uint32_t smt = 0, package = 0, apic = 0;
    bool terminated = false;
    for (uint32_t level = 0; level < 8; ++level) {
        read(ctx, leaf, level, &r);
        uint32_t count = r.ebx & 0xffffu, type = (r.ecx >> 8) & 0xffu;
        if (!count || !type) { terminated = true; break; }
        if (level == 0) apic = r.edx;
        else if (r.edx != apic) return false;
        if (type == 1) smt = count;
        if (count > package) package = count;
    }
    if (!terminated || !smt || !package || package < smt) return false;
    out->apic_id = apic;
    out->threads_per_core = smt;
    out->logical_per_package = package;
    out->topology_source = AETHER_CPU_TOPOLOGY_EXTENDED;
    return true;
}

bool aether_cpu_identify(aether_cpuid_read read, void *ctx, struct aether_cpu_info *out) {
    if (!read || !out) return false;
    *out = (struct aether_cpu_info){0};
    struct aether_cpuid_regs r;
    read(ctx, 0, 0, &r);
    out->max_basic = r.eax;
    word(out->vendor_id, r.ebx);
    word(out->vendor_id + 4, r.edx);
    word(out->vendor_id + 8, r.ecx);
    if (equal(out->vendor_id, "AuthenticAMD", 12)) out->vendor = AETHER_CPU_AMD;
    else if (equal(out->vendor_id, "GenuineIntel", 12)) out->vendor = AETHER_CPU_INTEL;
    for (unsigned i = 0; i < 12; ++i)
        if ((unsigned char)out->vendor_id[i] < 32 || (unsigned char)out->vendor_id[i] > 126)
            out->vendor_id[i] = ' ';
    if (out->max_basic < 1) return false;

    read(ctx, 1, 0, &r);
    uint32_t base_family = (r.eax >> 8) & 15u;
    out->family = base_family + (base_family == 15 ? (r.eax >> 20) & 255u : 0);
    out->model = (r.eax >> 4) & 15u;
    if (base_family == 6 || base_family == 15) out->model |= ((r.eax >> 16) & 15u) << 4;
    out->stepping = r.eax & 15u;
    out->apic_id = r.ebx >> 24;
    out->logical_per_package = (r.edx & (1u << 28)) ? (r.ebx >> 16) & 255u : 1u;
    if (!out->logical_per_package) out->logical_per_package = 1;
    if (r.edx & (1u << 0)) out->features |= AETHER_CPU_X87;
    if (r.edx & (1u << 3)) out->features |= AETHER_CPU_PSE;
    if (r.edx & (1u << 6)) out->features |= AETHER_CPU_PAE;
    if (r.edx & (1u << 24)) out->features |= AETHER_CPU_FXSR;
    if (r.edx & (1u << 25)) out->features |= AETHER_CPU_SSE;
    if (r.edx & (1u << 26)) out->features |= AETHER_CPU_SSE2;
    if (r.ecx & (1u << 28)) out->features |= AETHER_CPU_AVX;

    read(ctx, 0x80000000u, 0, &r);
    if (r.eax >= 0x80000000u) out->max_extended = r.eax;
    uint32_t ext_features = 0;
    if (out->max_extended >= 0x80000001u) {
        read(ctx, 0x80000001u, 0, &r);
        ext_features = r.ecx;
        if (r.edx & (1u << 20)) out->features |= AETHER_CPU_NX;
        if (r.edx & (1u << 29)) out->features |= AETHER_CPU_LONG_MODE;
        if (out->vendor == AETHER_CPU_AMD && (r.ecx & (1u << 2)))
            out->features |= AETHER_CPU_SVM;
    }
    if (out->max_extended >= 0x80000004u) {
        for (uint32_t leaf = 0; leaf < 3; ++leaf) {
            read(ctx, 0x80000002u + leaf, 0, &r);
            char *p = out->brand + leaf * 16;
            word(p, r.eax); word(p + 4, r.ebx); word(p + 8, r.ecx); word(p + 12, r.edx);
        }
        for (unsigned i = 0; i < 48; ++i)
            if ((unsigned char)out->brand[i] < 32 || (unsigned char)out->brand[i] > 126)
                out->brand[i] = ' ';
    }
    if (out->max_extended >= 0x80000007u) {
        read(ctx, 0x80000007u, 0, &r);
        if (r.edx & (1u << 8)) out->features |= AETHER_CPU_INVARIANT_TSC;
    }
    if (out->max_extended >= 0x80000008u) {
        read(ctx, 0x80000008u, 0, &r);
        out->physical_address_bits = (uint8_t)r.eax;
        out->virtual_address_bits = (uint8_t)(r.eax >> 8);
    }
    if (out->max_basic >= 7) {
        read(ctx, 7, 0, &r);
        if (r.ebx & (1u << 18)) out->features |= AETHER_CPU_RDSEED;
    }
    if (out->vendor == AETHER_CPU_AMD && (ext_features & (1u << 22)) &&
        out->max_extended >= 0x8000001eu) {
        read(ctx, 0x8000001eu, 0, &r);
        out->apic_id = r.eax;
        out->threads_per_core = ((r.ebx >> 8) & 255u) + 1u;
        out->amd_node_id = r.ecx & 255u;
        out->amd_nodes_per_package = ((r.ecx >> 8) & 7u) + 1u;
        out->topology_source = AETHER_CPU_TOPOLOGY_AMD;
    } else {
        bool found = out->max_basic >= 0x1fu && extended_topology(read, ctx, 0x1fu, out);
        if (!found && out->max_basic >= 0x0bu) (void)extended_topology(read, ctx, 0x0bu, out);
    }
    return true;
}

bool aether_cpu_current(struct aether_cpu_info *out) {
    return aether_cpu_identify(native_read, 0, out);
}
bool aether_cpu_supported(const struct aether_cpu_info *info) {
    return info && (info->features & AETHER_CPU_REQUIRED) == AETHER_CPU_REQUIRED;
}
