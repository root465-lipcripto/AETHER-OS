#ifndef AETHER_CPU_H
#define AETHER_CPU_H
#include <stdbool.h>
#include <stdint.h>

enum aether_cpu_vendor {
    AETHER_CPU_OTHER, AETHER_CPU_AMD, AETHER_CPU_INTEL
};
enum aether_cpu_topology_source {
    AETHER_CPU_TOPOLOGY_LEGACY, AETHER_CPU_TOPOLOGY_AMD,
    AETHER_CPU_TOPOLOGY_EXTENDED
};
enum aether_cpu_feature {
    AETHER_CPU_X87 = 1u << 0, AETHER_CPU_PAE = 1u << 1,
    AETHER_CPU_FXSR = 1u << 2, AETHER_CPU_SSE = 1u << 3,
    AETHER_CPU_SSE2 = 1u << 4, AETHER_CPU_NX = 1u << 5,
    AETHER_CPU_LONG_MODE = 1u << 6, AETHER_CPU_INVARIANT_TSC = 1u << 7,
    AETHER_CPU_SVM = 1u << 8, AETHER_CPU_AVX = 1u << 9,
    AETHER_CPU_RDSEED = 1u << 10, AETHER_CPU_PSE = 1u << 11
};
#define AETHER_CPU_REQUIRED (AETHER_CPU_X87 | AETHER_CPU_PAE | AETHER_CPU_FXSR | \
    AETHER_CPU_SSE | AETHER_CPU_SSE2 | AETHER_CPU_NX | AETHER_CPU_LONG_MODE | AETHER_CPU_PSE)

struct aether_cpuid_regs { uint32_t eax, ebx, ecx, edx; };
typedef void (*aether_cpuid_read)(void *context, uint32_t leaf, uint32_t subleaf,
                                  struct aether_cpuid_regs *out);
struct aether_cpu_info {
    char vendor_id[13], brand[49];
    enum aether_cpu_vendor vendor;
    enum aether_cpu_topology_source topology_source;
    uint32_t max_basic, max_extended, family, model, stepping, features;
    uint32_t apic_id, logical_per_package, threads_per_core;
    uint32_t amd_node_id, amd_nodes_per_package;
    uint8_t physical_address_bits, virtual_address_bits;
};
/* Decode only advertised leaves. Unknown topology fields remain zero. */
bool aether_cpu_identify(aether_cpuid_read read, void *context,
                         struct aether_cpu_info *out);
bool aether_cpu_current(struct aether_cpu_info *out);
bool aether_cpu_supported(const struct aether_cpu_info *info);
#endif
