#include "tlb.h"
#include "lapic.h"
#include "smp.h"

static uint64_t generation;
static uint64_t acknowledged[AETHER_SMP_CPU_MAX];
static uint64_t active_roots[AETHER_SMP_CPU_MAX];
static bool enabled;
#if AETHER_TEST_TLB == 1
static uintptr_t probe_address;
static uint64_t probe_values[AETHER_SMP_CPU_MAX];
static uint64_t flush_counts[AETHER_SMP_CPU_MAX];
static uint64_t test_root, saved_cr3[AETHER_SMP_CPU_MAX], saved_root[AETHER_SMP_CPU_MAX];
static unsigned root_action;
#endif

static void reload_cr3(void) {
    uint64_t root;
    __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=&r"(root) : : "memory");
}

void aether_tlb_enable(bool value) { enabled = value; }

void aether_tlb_poll(void) {
    uint32_t cpu = aether_smp_cpu_index();
    uint64_t requested = __atomic_load_n(&generation, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&acknowledged[cpu], __ATOMIC_RELAXED) == requested) return;
#if AETHER_TEST_TLB == 1
    if (root_action) {
        uint64_t current;
        if (root_action == 1u) {
            __asm__ volatile("mov %%cr3, %0" : "=r"(current));
            saved_cr3[cpu] = current;
            saved_root[cpu] = active_roots[cpu];
            current = test_root;
        } else current = saved_cr3[cpu];
        __asm__ volatile("mov %0, %%cr3" : : "r"(current) : "memory");
        active_roots[cpu] = root_action == 1u ? test_root : saved_root[cpu];
    } else if (probe_address) probe_values[cpu] = *(volatile uint64_t *)probe_address;
    else {
        reload_cr3();
        ++flush_counts[cpu];
    }
#else
    reload_cr3();
#endif
    __atomic_store_n(&acknowledged[cpu], requested, __ATOMIC_RELEASE);
}

/* A missed invalidation cannot be recovered by continuing to free pages. */
static __attribute__((noreturn)) void shootdown_failed(void) {
    static const char message[] = "AETHER TLB SHOOTDOWN FAILED\n";
    for (unsigned i = 0; i < sizeof(message) - 1u; ++i)
        __asm__ volatile("outb %0, %1" : : "a"((uint8_t)message[i]), "Nd"((uint16_t)0x3f8));
    for (;;) __asm__ volatile("cli; hlt");
}

static void synchronize(void) {
    if (!enabled) return;
    uint32_t self = aether_smp_cpu_index(), count = aether_smp_cpu_count();
    uint64_t request = __atomic_add_fetch(&generation, 1u, __ATOMIC_RELEASE);
    aether_tlb_poll();
    for (uint32_t cpu = 0; cpu < count; ++cpu) {
        if (cpu != self && !aether_lapic_send_fixed(aether_smp_apic_id(cpu), AETHER_TLB_VECTOR))
            shootdown_failed();
    }
    for (unsigned spin = 0; spin < 100000000u; ++spin) {
        bool complete = true;
        for (uint32_t cpu = 0; cpu < count; ++cpu)
            if (__atomic_load_n(&acknowledged[cpu], __ATOMIC_ACQUIRE) != request)
                complete = false;
        if (complete) return;
        __asm__ volatile("pause");
    }
    shootdown_failed();
}

void aether_tlb_flush(void) {
    if (enabled) synchronize();
    else reload_cr3();
}

#if AETHER_TEST_TLB == 1
/* Probe without invalidating. This detects stale translations left by a
   missing shootdown rather than concealing them with a fresh CR3 reload. */
bool aether_tlb_test_probe(uintptr_t address, uint64_t expected) {
    if (!enabled || !address) return false;
    probe_address = address;
    synchronize();
    probe_address = 0;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        if (probe_values[cpu] != expected) return false;
    return true;
}
uint64_t aether_tlb_test_flush_count(uint32_t cpu) {
    return cpu < aether_smp_cpu_count() ? flush_counts[cpu] : 0;
}
bool aether_tlb_test_switch_root(uint64_t root) {
    if (!enabled || (root & 0xfffu)) return false;
    test_root = root;
    root_action = root ? 1u : 2u;
    synchronize();
    root_action = 0;
    return true;
}
void aether_tlb_test_restore_local_root(void) {
    uint32_t cpu = aether_smp_cpu_index();
    __asm__ volatile("mov %0, %%cr3" : : "r"(saved_cr3[cpu]) : "memory");
    __atomic_store_n(&active_roots[cpu], saved_root[cpu], __ATOMIC_RELEASE);
}
#endif

void aether_tlb_interrupt(void) {
    aether_tlb_poll();
    aether_lapic_eoi();
}

void aether_tlb_set_root(uint64_t root) {
    __atomic_store_n(&active_roots[aether_smp_cpu_index()], root, __ATOMIC_RELEASE);
}
bool aether_tlb_root_in_use(uint64_t root) {
    if (!root) return false;
    for (uint32_t cpu = 0; cpu < aether_smp_cpu_count(); ++cpu)
        if (__atomic_load_n(&active_roots[cpu], __ATOMIC_ACQUIRE) == root) return true;
    return false;
}
