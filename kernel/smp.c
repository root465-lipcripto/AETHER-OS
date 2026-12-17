#include "smp.h"
#include "lapic.h"
#include "memory.h"
#include "vm.h"
#include "fpu.h"
#include "tls.h"
#include <stddef.h>

#define AP_STACK_PAGES 4u
#define AP_IST_PAGES 4u
#define AP_IST_TEST_VECTOR 49u
#define AP_WAIT_MS 100u
#define AP_READY 1u
#define AP_BAD_ID 2u
#define AP_TIMER_FAILED 3u
#define AP_JOB_QUEUED 1u
#define AP_JOB_RUNNING 2u
#define AP_JOB_DONE 3u

extern const uint8_t aether_ap_trampoline_start[], aether_ap_trampoline_end[];
extern const uint8_t aether_ap_protected[], aether_ap_long[];
extern void aether_ap_fault_halt(void);
extern void aether_ap_timer_irq(void);
extern void aether_ap_spurious_irq(void);
struct ap_idtr;
extern void aether_ap_load_gdt(const struct ap_idtr *descriptor);

struct ap_tss {
    uint32_t reserved0;
    uint64_t rsp[3], reserved1, ist[7], reserved2;
    uint16_t reserved3, io_map_base;
} __attribute__((packed));
_Static_assert(sizeof(struct ap_tss) == 104, "AP TSS layout");
struct ap_mailbox {
    struct ap_mailbox *self; /* GS:0 on the owning AP */
    uint32_t status, expected_id, actual_id, reserved;
    uint64_t stack_base, stack_pointer, cr3, timer_ticks, ist_pointer;
    struct ap_tss tss;
    uint64_t gdt[7] __attribute__((aligned(16)));
    uint32_t job_state;
    uint64_t (*job)(const uint8_t *, size_t);
    const uint8_t *job_data;
    size_t job_size;
    uint64_t job_result;
    bool accepted; /* BSP confirmed this AP before any work was queued. */
    uint32_t scheduler_active;
};
_Static_assert(offsetof(struct ap_mailbox, ist_pointer) == 56, "IST test assembly ABI");
struct ap_config {
    uint64_t cr3, stack, entry, argument;
};
_Static_assert(sizeof(struct ap_config) == 32, "trampoline mailbox ABI");
struct ap_gate {
    uint16_t low, selector;
    uint8_t ist, attributes;
    uint16_t middle;
    uint32_t high, reserved;
} __attribute__((packed));
struct ap_idtr { uint16_t limit; uint64_t base; } __attribute__((packed));
_Static_assert(sizeof(struct ap_gate) == 16, "AP IDT gate");
static struct ap_gate ap_idt[256] __attribute__((aligned(16)));
static struct ap_mailbox mailboxes[AETHER_ACPI_CPU_MAX];
static bool started;
static uint32_t cpu_count = 1;
static uint8_t cpu_indices[256];
static uint8_t cpu_apic_ids[AETHER_SMP_CPU_MAX];
static struct ap_mailbox *cpu_mailboxes[AETHER_SMP_CPU_MAX];
static uint32_t scheduler_enabled;
extern void aether_kernel_load_scheduler_idt(void);

static void load_ap_idt(void) {
    struct ap_idtr idtr = {sizeof(ap_idt) - 1u, (uintptr_t)ap_idt};
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}
static void restore_ap_gs(struct ap_mailbox *mailbox) {
    uintptr_t base = (uintptr_t)mailbox;
    __asm__ volatile("wrmsr" : : "c"(0xc0000101u), "a"((uint32_t)base),
                     "d"((uint32_t)(base >> 32)) : "memory");
}
static void scheduler_idle(struct ap_mailbox *mailbox) {
    __asm__ volatile("cli" ::: "memory");
    aether_kernel_load_scheduler_idt();
    __atomic_store_n(&mailbox->scheduler_active, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&scheduler_enabled, __ATOMIC_ACQUIRE))
        __asm__ volatile("sti; hlt; cli" ::: "memory");
    load_ap_idt();
    restore_ap_gs(mailbox);
    __atomic_store_n(&mailbox->scheduler_active, 0u, __ATOMIC_RELEASE);
}


static uint32_t local_id(void) {
    uint32_t a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return b >> 24;
}

__attribute__((noreturn, noinline))
static void ap_entry(struct ap_mailbox *mailbox) {
    aether_tls_init_cpu();
    if (!aether_fpu_init_cpu()) {
        __atomic_store_n(&mailbox->status, AP_BAD_ID, __ATOMIC_RELEASE);
        for (;;) __asm__ volatile("cli; hlt" ::: "memory");
    }
    uintptr_t base = (uintptr_t)mailbox;
    __asm__ volatile("wrmsr" : : "c"(0xc0000101u), "a"((uint32_t)base),
                     "d"((uint32_t)(base >> 32)) : "memory");
    struct ap_idtr gdtr = {sizeof(mailbox->gdt) - 1u, (uintptr_t)mailbox->gdt};
    aether_ap_load_gdt(&gdtr);
    struct ap_idtr idtr = {sizeof(ap_idt) - 1u, (uintptr_t)ap_idt};
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
    __asm__ volatile("int $49" ::: "memory");
    uint64_t rsp, cr3;
    __asm__ volatile("mov %%rsp, %0; mov %%cr3, %1" : "=r"(rsp), "=r"(cr3));
    mailbox->actual_id = local_id();
    mailbox->stack_pointer = rsp;
    mailbox->cr3 = cr3;
    if (mailbox->actual_id != mailbox->expected_id || !aether_lapic_secondary_timer_init()) {
        __atomic_store_n(&mailbox->status,
            mailbox->actual_id != mailbox->expected_id ? AP_BAD_ID : AP_TIMER_FAILED,
            __ATOMIC_RELEASE);
        for (;;) __asm__ volatile("cli; hlt" ::: "memory");
    }
    /* The first two local timer interrupts complete startup verification.
       Work runs on this CPU's kernel stack, outside interrupt context. */
    for (;;) {
        if (__atomic_load_n(&scheduler_enabled, __ATOMIC_ACQUIRE)) {
            scheduler_idle(mailbox);
            continue;
        }
        uint32_t queued = AP_JOB_QUEUED;
        if (__atomic_compare_exchange_n(&mailbox->job_state, &queued, AP_JOB_RUNNING,
                                         false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            mailbox->job_result = mailbox->job(mailbox->job_data, mailbox->job_size);
            __atomic_store_n(&mailbox->job_state, AP_JOB_DONE, __ATOMIC_RELEASE);
        } else {
            /* A timer wakes the CPU if work was queued just before HLT. */
            __asm__ volatile("sti; hlt" ::: "memory");
        }
    }
}

void aether_smp_timer_dispatch(void) {
    struct ap_mailbox *mailbox;
    __asm__ volatile("movq %%gs:0, %0" : "=r"(mailbox));
    uint64_t ticks = __atomic_add_fetch(&mailbox->timer_ticks, 1u, __ATOMIC_RELAXED);
    aether_lapic_eoi();
    if (ticks == 2u) __atomic_store_n(&mailbox->status, AP_READY, __ATOMIC_RELEASE);
}

static void set_gate(unsigned vector, uintptr_t handler) {
    ap_idt[vector].low = (uint16_t)handler;
    ap_idt[vector].selector = 0x08;
    ap_idt[vector].ist = 0;
    ap_idt[vector].attributes = 0x8e;
    ap_idt[vector].middle = (uint16_t)(handler >> 16);
    ap_idt[vector].high = (uint32_t)(handler >> 32);
    ap_idt[vector].reserved = 0;
}
static void prepare_idt(void) {
    uintptr_t fault, timer, spurious;
    /* The kernel image can be relocated by UEFI. Avoid absolute function
       addresses in the linked image when constructing interrupt gates. */
    __asm__ volatile("lea aether_ap_fault_halt(%%rip), %0; "
                     "lea aether_ap_timer_irq(%%rip), %1; "
                     "lea aether_ap_spurious_irq(%%rip), %2"
                     : "=r"(fault), "=r"(timer), "=r"(spurious));
    for (unsigned i = 0; i < 256; ++i) set_gate(i, fault);
    set_gate(AETHER_LAPIC_TIMER_VECTOR, timer);
    set_gate(AETHER_LAPIC_SPURIOUS_VECTOR, spurious);
    uintptr_t ist_test;
    __asm__ volatile("lea aether_ap_ist_test_irq(%%rip), %0" : "=r"(ist_test));
    set_gate(AP_IST_TEST_VECTOR, ist_test);
    ap_idt[8].ist = 1; /* Double fault */
    ap_idt[AP_IST_TEST_VECTOR].ist = 1;
}

static void prepare_cpu_tables(struct ap_mailbox *mailbox, uint64_t stack) {
    mailbox->tss.rsp[0] = stack + AP_STACK_PAGES * AETHER_PAGE_SIZE;
    mailbox->tss.ist[0] = stack + (AP_STACK_PAGES + AP_IST_PAGES) * AETHER_PAGE_SIZE;
    mailbox->tss.io_map_base = sizeof(mailbox->tss);
    mailbox->gdt[0] = 0;
    mailbox->gdt[1] = UINT64_C(0x00af9b000000ffff);
    mailbox->gdt[2] = UINT64_C(0x00cf93000000ffff);
    uintptr_t base = (uintptr_t)&mailbox->tss;
    uint64_t limit = sizeof(mailbox->tss) - 1u;
    mailbox->gdt[3] = (limit & 0xffffu) | ((base & 0xffffffu) << 16) |
        (UINT64_C(0x89) << 40) | ((limit & 0xf0000u) << 32) |
        ((base & 0xff000000u) << 32);
    mailbox->gdt[4] = base >> 32;
    mailbox->gdt[5] = UINT64_C(0x00affa000000ffff);
    mailbox->gdt[6] = UINT64_C(0x00cff2000000ffff);
}

static bool prepare_trampoline(uint64_t address) {
    size_t size = (uintptr_t)aether_ap_trampoline_end - (uintptr_t)aether_ap_trampoline_start;
    if (size != 0x280u || !address || address >= 0xa0000u) return false;
    volatile uint8_t *page = (volatile uint8_t *)(uintptr_t)address;
    for (size_t i = 0; i < 4096; ++i)
        page[i] = i < size ? aether_ap_trampoline_start[i] : 0;
    *(volatile uint32_t *)(uintptr_t)(address + 0x242u) = (uint32_t)(address + 0x260u);
    *(volatile uint32_t *)(uintptr_t)(address + 0x248u) =
        (uint32_t)(address + ((uintptr_t)aether_ap_protected - (uintptr_t)aether_ap_trampoline_start));
    *(volatile uint32_t *)(uintptr_t)(address + 0x250u) =
        (uint32_t)(address + ((uintptr_t)aether_ap_long - (uintptr_t)aether_ap_trampoline_start));
    __asm__ volatile("mfence" ::: "memory");
    return aether_vm_seal_ap_trampoline(address);
}

extern const uint8_t __kernel_text_start[], __kernel_text_end[];

/* Read-only kernel text is divided into independent jobs for the startup
   check. The bootstrap CPU recomputes each result before accepting it. */
__attribute__((noinline, used))
static uint64_t hash_text(const uint8_t *data, size_t size) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void verify_parallel_work(struct aether_smp_result *result) {
    if (!result->online || result->online == 1u) return;
    uintptr_t begin, end;
    uint64_t (*hash)(const uint8_t *, size_t);
    /* These addresses must follow the UEFI relocation of the kernel. */
    __asm__ volatile("lea __kernel_text_start(%%rip), %0; "
                     "lea __kernel_text_end(%%rip), %1; "
                     "lea hash_text(%%rip), %2"
                     : "=r"(begin), "=r"(end), "=r"(hash));
    uint32_t count = result->online - 1u;
    size_t length = end - begin;
    uint32_t ordinal = 0;
    for (uint32_t i = 0; i < AETHER_ACPI_CPU_MAX; ++i) {
        struct ap_mailbox *m = &mailboxes[i];
        if (!m->accepted) continue;
        size_t first = length * ordinal / count;
        size_t last = length * (ordinal + 1u) / count;
        ++ordinal;
        m->job = hash;
        m->job_data = (const uint8_t *)(begin + first);
        m->job_size = last - first;
        __atomic_store_n(&m->job_state, AP_JOB_QUEUED, __ATOMIC_RELEASE);
    }
    for (uint32_t i = 0; i < AETHER_ACPI_CPU_MAX; ++i) {
        struct ap_mailbox *m = &mailboxes[i];
        if (!m->accepted) continue;
        uint64_t expected = hash(m->job_data, m->job_size);
        unsigned ms;
        for (ms = 0; ms < 200u; ++ms) {
            if (__atomic_load_n(&m->job_state, __ATOMIC_ACQUIRE) == AP_JOB_DONE) break;
            if (!aether_lapic_delay_us(1000u)) break;
        }
        if (__atomic_load_n(&m->job_state, __ATOMIC_ACQUIRE) == AP_JOB_DONE &&
            m->job_result == expected) ++result->work_verified;
        else ++result->work_failed;
        /* Mailboxes and text remain allocated even if a job finishes late. */
    }
}

struct aether_smp_result aether_smp_start(const struct aether_boot_info *boot,
                                          const struct aether_acpi_topology *topology) {
    struct aether_smp_result result = {.online = 1};
    if (started || !topology || !aether_lapic_timer_active()) return result;
    started = true;
    uint32_t bsp = aether_lapic_id();
    cpu_apic_ids[0] = (uint8_t)bsp;
    bool found_bsp = false;
    for (uint32_t i = 0; i < topology->cpu_count; ++i)
        if ((topology->cpus[i].flags & 1u) && topology->cpus[i].apic_id == bsp)
            found_bsp = true;
    if (!found_bsp) return result;
    uint64_t address = aether_memory_ap_startup_address(boot);
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    if (!address || cr3 >= UINT64_C(0x100000000) || (cr3 & 0xfffu) ||
        !prepare_trampoline(address)) return result;
    prepare_idt();
    result.trampoline_ready = true;
    volatile struct ap_config *config = (volatile struct ap_config *)(uintptr_t)(address + 4096u);
    for (uint32_t i = 0; i < topology->cpu_count; ++i) {
        const struct aether_acpi_cpu *cpu = &topology->cpus[i];
        if (!(cpu->flags & 1u) || cpu->apic_id == bsp) continue;
        if (cpu->apic_id >= 0xffu) { ++result.unsupported; continue; }
        uint64_t stack = aether_page_alloc_contiguous(AP_STACK_PAGES + AP_IST_PAGES);
        if (!stack) { ++result.failed; break; }
        struct ap_mailbox *mailbox = &mailboxes[i];
        mailbox->self = mailbox;
        mailbox->expected_id = cpu->apic_id;
        mailbox->stack_base = stack;
        prepare_cpu_tables(mailbox, stack);
        config->cr3 = cr3;
        config->stack = stack + AP_STACK_PAGES * AETHER_PAGE_SIZE;
        config->entry = (uintptr_t)ap_entry;
        config->argument = (uintptr_t)mailbox;
        __asm__ volatile("mfence" ::: "memory");
        ++result.attempted;
        bool sent = aether_lapic_send_init((uint8_t)cpu->apic_id) &&
                    aether_lapic_delay_us(10000u) &&
                    aether_lapic_send_startup((uint8_t)cpu->apic_id, (uint8_t)(address >> 12)) &&
                    aether_lapic_delay_us(200u) &&
                    aether_lapic_send_startup((uint8_t)cpu->apic_id, (uint8_t)(address >> 12));
        if (sent) {
            for (unsigned ms = 0; ms < AP_WAIT_MS &&
                 !__atomic_load_n(&mailbox->status, __ATOMIC_ACQUIRE); ++ms)
                if (!aether_lapic_delay_us(1000u)) break;
        }
        if (__atomic_load_n(&mailbox->status, __ATOMIC_ACQUIRE) != AP_READY ||
            mailbox->actual_id != cpu->apic_id ||
            mailbox->stack_pointer < stack ||
            mailbox->stack_pointer >= stack + AP_STACK_PAGES * AETHER_PAGE_SIZE ||
            mailbox->cr3 != cr3 ||
            mailbox->ist_pointer < stack + AP_STACK_PAGES * AETHER_PAGE_SIZE ||
            mailbox->ist_pointer >= stack + (AP_STACK_PAGES + AP_IST_PAGES) * AETHER_PAGE_SIZE) {
            ++result.failed;
            /* A late AP may still read this configuration. Retain its stack and
               leave the mailbox untouched; do not start another processor. */
            break;
        }
        mailbox->accepted = true;
        cpu_indices[cpu->apic_id] = (uint8_t)result.online;
        cpu_apic_ids[result.online] = (uint8_t)cpu->apic_id;
        cpu_mailboxes[result.online] = mailbox;
        ++result.online;
        __atomic_store_n(&cpu_count, result.online, __ATOMIC_RELEASE);
    }
    verify_parallel_work(&result);
    return result;
}

bool aether_smp_cpu_observed(uint32_t index, uint32_t *id, uint64_t *stack, uint64_t *cr3, uint64_t *ticks, uint64_t *ist) {
    if (index >= AETHER_ACPI_CPU_MAX || !mailboxes[index].accepted ||
        __atomic_load_n(&mailboxes[index].status, __ATOMIC_ACQUIRE) != AP_READY) return false;
    if (id) *id = mailboxes[index].actual_id;
    if (stack) *stack = mailboxes[index].stack_pointer;
    if (cr3) *cr3 = mailboxes[index].cr3;
    if (ticks) *ticks = __atomic_load_n(&mailboxes[index].timer_ticks, __ATOMIC_RELAXED);
    if (ist) *ist = mailboxes[index].ist_pointer;
    return true;
}

uint32_t aether_smp_cpu_count(void) {
    return __atomic_load_n(&cpu_count, __ATOMIC_ACQUIRE);
}
uint8_t aether_smp_apic_id(uint32_t cpu) {
    return cpu < aether_smp_cpu_count() ? cpu_apic_ids[cpu] : 0xffu;
}
uint32_t aether_smp_cpu_index(void) {
    if (aether_smp_cpu_count() == 1u) return 0;
    return cpu_indices[local_id()];
}
void aether_smp_set_rsp0(uint32_t cpu, uintptr_t stack) {
    if (cpu && cpu < aether_smp_cpu_count() && cpu_mailboxes[cpu])
        cpu_mailboxes[cpu]->tss.rsp[0] = stack;
}
bool aether_smp_scheduler_enable(bool enabled) {
    __atomic_store_n(&scheduler_enabled, enabled ? 1u : 0u, __ATOMIC_RELEASE);
    uint32_t count = aether_smp_cpu_count();
    for (unsigned ms = 0; ms < 500u; ++ms) {
        bool matched = true;
        for (uint32_t i = 1; i < count; ++i)
            if (__atomic_load_n(&cpu_mailboxes[i]->scheduler_active, __ATOMIC_ACQUIRE) !=
                (enabled ? 1u : 0u)) matched = false;
        if (matched) return true;
        if (!aether_lapic_delay_us(1000u)) break;
    }
    return false;
}
