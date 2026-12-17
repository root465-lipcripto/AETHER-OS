#include "cpu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct fixture {
    const char *vendor;
    uint32_t basic, extended, signature, ext_features, topology_id;
    unsigned bad_topology;
};
static uint32_t word(const char *p) {
    return (uint8_t)p[0] | (uint32_t)(uint8_t)p[1] << 8 |
        (uint32_t)(uint8_t)p[2] << 16 | (uint32_t)(uint8_t)p[3] << 24;
}
static void read_fixture(void *ctx, uint32_t leaf, uint32_t sub,
                         struct aether_cpuid_regs *r) {
    const struct fixture *f = ctx;
    assert(leaf <= f->basic || (leaf >= 0x80000000u && leaf <= f->extended));
    *r = (struct aether_cpuid_regs){0};
    switch (leaf) {
    case 0:
        r->eax = f->basic;
        r->ebx = word(f->vendor); r->edx = word(f->vendor + 4); r->ecx = word(f->vendor + 8);
        break;
    case 1:
        r->eax = f->signature; r->ebx = 0x12080000;
        r->edx = (1u << 0) | (1u << 3) | (1u << 6) | (1u << 24) | (1u << 25) |
                 (1u << 26) | (1u << 28);
        r->ecx = 1u << 28;
        break;
    case 7: r->ebx = 1u << 18; break;
    case 0x80000000u: r->eax = f->extended; break;
    case 0x80000001u:
        r->ecx = f->ext_features; r->edx = (1u << 20) | (1u << 29); break;
    case 0x80000002u: case 0x80000003u: case 0x80000004u:
        r->eax = r->ebx = r->ecx = r->edx = word("Test"); break;
    case 0x80000007u: r->edx = 1u << 8; break;
    case 0x80000008u: r->eax = 48 | (48u << 8); break;
    case 0x8000001eu:
        assert(f->ext_features & (1u << 22));
        r->eax = f->topology_id; r->ebx = (1u << 8) | 7;
        r->ecx = (1u << 8) | 3; break;
    case 0x1f: case 0x0b:
        if (sub < 2 || f->bad_topology == 2) {
            r->ebx = sub ? 8 : 2; r->ecx = ((sub + 1) << 8) | sub;
            r->edx = f->topology_id + (f->bad_topology && sub ? 1 : 0);
        }
        break;
    default: assert(!"unexpected leaf");
    }
}
int main(void) {
    struct aether_cpu_info cpu;
    struct fixture f = {"AuthenticAMD", 7, 0x8000001e, 0x00800f12,
                        (1u << 22) | (1u << 2), 0x1234, false};
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.vendor == AETHER_CPU_AMD && !strcmp(cpu.vendor_id, "AuthenticAMD"));
    assert(cpu.family == 23 && cpu.model == 1 && cpu.stepping == 2);
    assert(cpu.topology_source == AETHER_CPU_TOPOLOGY_AMD && cpu.apic_id == 0x1234);
    assert(cpu.threads_per_core == 2 && cpu.amd_node_id == 3 && cpu.amd_nodes_per_package == 2);
    assert(cpu.physical_address_bits == 48 && cpu.virtual_address_bits == 48);
    assert((cpu.features & (AETHER_CPU_SVM | AETHER_CPU_AVX | AETHER_CPU_RDSEED |
            AETHER_CPU_INVARIANT_TSC)) == (AETHER_CPU_SVM | AETHER_CPU_AVX |
            AETHER_CPU_RDSEED | AETHER_CPU_INVARIANT_TSC));
    assert(aether_cpu_supported(&cpu));
    cpu.features &= ~AETHER_CPU_NX;
    assert(!aether_cpu_supported(&cpu));
    f = (struct fixture){"GenuineIntel", 0x1f, 0x80000008, 0x000906e9, 0, 42, false};
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.vendor == AETHER_CPU_INTEL && cpu.family == 6 && cpu.model == 0x9e);
    assert(cpu.topology_source == AETHER_CPU_TOPOLOGY_EXTENDED && cpu.apic_id == 42 &&
           cpu.threads_per_core == 2 && cpu.logical_per_package == 8);
    f.bad_topology = true;
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.topology_source == AETHER_CPU_TOPOLOGY_LEGACY && cpu.apic_id == 0x12 &&
           cpu.threads_per_core == 0);
    f.bad_topology = 2;
    /* A topology leaf with no terminating subleaf is incomplete. */
    f.topology_id = 42;
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.topology_source == AETHER_CPU_TOPOLOGY_LEGACY);
    f = (struct fixture){"AuthenticAMD", 1, 0x80000001, 0x00000521, 0, 0, false};
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.family == 5 && cpu.model == 2 && cpu.topology_source == AETHER_CPU_TOPOLOGY_LEGACY);
    f.extended = 0x8000001e;
    assert(aether_cpu_identify(read_fixture, &f, &cpu));
    assert(cpu.topology_source == AETHER_CPU_TOPOLOGY_LEGACY);
    f.basic = 0;
    assert(!aether_cpu_identify(read_fixture, &f, &cpu));
    assert(!aether_cpu_identify(0, &f, &cpu) && !aether_cpu_identify(read_fixture, &f, 0));
    assert(!aether_cpu_supported(0));
    puts("CPU identification, AMD topology, feature policy and fallback passed");
    return 0;
}
