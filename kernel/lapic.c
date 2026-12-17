#include "lapic.h"
#include "vm.h"

#define IA32_APIC_BASE 0x1bu
#define IA32_PAT 0x277u
#define APIC_BASE_MASK UINT64_C(0x000ffffffffff000)
#define APIC_ENABLE (UINT64_C(1) << 11)
#define APIC_X2 (UINT64_C(1) << 10)
#define REG_ID 0x020u
#define REG_VERSION 0x030u
#define REG_EOI 0x0b0u
#define REG_SVR 0x0f0u
#define REG_TIMER 0x320u
#define REG_INITIAL 0x380u
#define REG_CURRENT 0x390u
#define REG_DIVIDE 0x3e0u
#define TIMER_MASK (1u << 16)
#define TIMER_PERIODIC (1u << 17)
#define PIT_HZ 1193182u
#define PIT_SAMPLE 11932u
#define SAMPLE_POLLS 100000000u
static volatile uint32_t *registers;
static uint32_t period;

static void cpuid1(uint32_t *edx) {
    uint32_t a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    *edx = d;
}
static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return lo | (uint64_t)hi << 32;
}
static uint8_t inb(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static uint32_t read_reg(unsigned offset) { return registers[offset / 4u]; }
static void write_reg(unsigned offset, uint32_t value) {
    registers[offset / 4u] = value;
    /* A read of the APIC ID orders posted MMIO writes. */
    (void)registers[REG_ID / 4u];
}
static uint32_t sample(void) {
    uint8_t saved = inb(0x61);
    outb(0x61, (uint8_t)(saved & ~3u));
    outb(0x43, 0xb0); /* channel 2, mode 0, low/high byte */
    outb(0x42, (uint8_t)PIT_SAMPLE);
    outb(0x42, (uint8_t)(PIT_SAMPLE >> 8));
    write_reg(REG_INITIAL, UINT32_MAX);
    outb(0x61, (uint8_t)((saved & ~2u) | 1u));
    unsigned polls;
    for (polls = 0; polls < SAMPLE_POLLS; ++polls)
        if (inb(0x61) & 0x20u) break;
    uint32_t current = read_reg(REG_CURRENT);
    write_reg(REG_INITIAL, 0);
    outb(0x61, saved);
    if (polls == SAMPLE_POLLS || current == 0 || current == UINT32_MAX) return 0;
    return UINT32_MAX - current;
}
static uint32_t median(uint32_t a, uint32_t b, uint32_t c) {
    if (a > b) { uint32_t t = a; a = b; b = t; }
    if (b > c) { uint32_t t = b; b = c; c = t; }
    return a > b ? a : b;
}
static bool close_samples(uint32_t a, uint32_t b) {
    uint32_t high = a > b ? a : b, low = a > b ? b : a;
    return low && high - low <= high / 4u;
}
bool aether_lapic_timer_init(uint64_t address) {
    if (period) return true;
    uint32_t features;
    cpuid1(&features);
    if (!(features & (1u << 5)) || !(features & (1u << 9))) return false;
    uint64_t base = rdmsr(IA32_APIC_BASE);
    if (!(base & APIC_ENABLE) || (base & APIC_X2) || (base & APIC_BASE_MASK) != address ||
        !address || address >= AETHER_VM_DIRECT_MAP_LIMIT || (address & 0xfffu)) return false;
    /* PCD+PWT selects PAT entry 3. Require its uncacheable type when PAT exists. */
    if ((features & (1u << 16)) && ((rdmsr(IA32_PAT) >> 24) & 0xffu) != 0) return false;
    if (!aether_vm_mark_mmio(address)) return false;
    registers = (volatile uint32_t *)(uintptr_t)address;
    uint32_t version = read_reg(REG_VERSION);
    if ((version & 0xffu) < 0x10u || ((version >> 16) & 0xffu) < 3u) {
        registers = 0; return false;
    }
    uint32_t saved_svr = read_reg(REG_SVR), saved_lvt = read_reg(REG_TIMER);
    uint32_t saved_div = read_reg(REG_DIVIDE), saved_initial = read_reg(REG_INITIAL);
    /* Allow EOI broadcasts for level-triggered I/O APIC routes. */
    write_reg(REG_SVR, (saved_svr & ~(0xffu | (1u << 12))) | 0x100u | AETHER_LAPIC_SPURIOUS_VECTOR);
    write_reg(REG_TIMER, TIMER_MASK | AETHER_LAPIC_TIMER_VECTOR);
    write_reg(REG_DIVIDE, 3u); /* divide by 16 */
    uint32_t a = sample(), b = sample(), c = sample();
    uint32_t ticks = median(a, b, c);
    uint64_t count = (uint64_t)ticks * PIT_HZ / ((uint64_t)PIT_SAMPLE * 100u);
    bool stable = close_samples(a, b) || close_samples(a, c) || close_samples(b, c);
    bool running = false;
    if (stable && count >= 100 && count <= UINT32_MAX) {
        write_reg(REG_TIMER, TIMER_PERIODIC | AETHER_LAPIC_TIMER_VECTOR);
        write_reg(REG_INITIAL, (uint32_t)count);
        for (unsigned i = 0; i < 100000u; ++i) {
            uint32_t current = read_reg(REG_CURRENT);
            if (current && current < count) { running = true; break; }
            __asm__ volatile("pause");
        }
    }
    if (!running) {
        write_reg(REG_TIMER, TIMER_MASK | AETHER_LAPIC_TIMER_VECTOR);
        write_reg(REG_INITIAL, 0);
        write_reg(REG_DIVIDE, saved_div);
        write_reg(REG_INITIAL, saved_initial);
        write_reg(REG_TIMER, saved_lvt);
        write_reg(REG_SVR, saved_svr);
        registers = 0; return false;
    }
    period = (uint32_t)count;
    return true;
}
bool aether_lapic_timer_active(void) { return period != 0; }
uint32_t aether_lapic_timer_period(void) { return period; }
uint8_t aether_lapic_id(void) { return period ? (uint8_t)(read_reg(REG_ID) >> 24) : 0xff; }
void aether_lapic_eoi(void) { if (registers) write_reg(REG_EOI, 0); }

#define REG_ICR_LOW 0x300u
#define REG_ICR_HIGH 0x310u
static bool icr_idle(void) {
    for (unsigned i = 0; i < 1000000u; ++i) {
        if (!(read_reg(REG_ICR_LOW) & (1u << 12))) return true;
        __asm__ volatile("pause");
    }
    return false;
}
static bool send_ipi(uint8_t destination, uint32_t command) {
    if (!period || destination == 0xffu || !icr_idle()) return false;
    write_reg(REG_ICR_HIGH, (uint32_t)destination << 24);
    write_reg(REG_ICR_LOW, command);
    return icr_idle();
}
bool aether_lapic_send_init(uint8_t destination) {
    return send_ipi(destination, 0xc500u);
}
bool aether_lapic_send_startup(uint8_t destination, uint8_t vector) {
    return send_ipi(destination, 0x4600u | vector);
}
bool aether_lapic_send_fixed(uint8_t destination, uint8_t vector) {
    return vector >= 32u && vector < 255u && send_ipi(destination, 0x4000u | vector);
}
bool aether_lapic_delay_us(uint32_t microseconds) {
    if (!microseconds || microseconds > 50000u) return false;
    uint32_t count = (uint32_t)(((uint64_t)PIT_HZ * microseconds + 999999u) / 1000000u);
    uint8_t saved = inb(0x61);
    outb(0x61, (uint8_t)(saved & ~3u));
    outb(0x43, 0xb0);
    outb(0x42, (uint8_t)count);
    outb(0x42, (uint8_t)(count >> 8));
    outb(0x61, (uint8_t)((saved & ~2u) | 1u));
    unsigned i;
    for (i = 0; i < SAMPLE_POLLS; ++i)
        if (inb(0x61) & 0x20u) break;
    outb(0x61, saved);
    return i != SAMPLE_POLLS;
}

bool aether_lapic_secondary_timer_init(void) {
    if (!period || !registers) return false;
    uint64_t base = rdmsr(IA32_APIC_BASE);
    if (!(base & APIC_ENABLE) || (base & APIC_X2) ||
        (base & APIC_BASE_MASK) != (uintptr_t)registers) return false;
    uint32_t version = read_reg(REG_VERSION);
    if ((version & 0xffu) < 0x10u || ((version >> 16) & 0xffu) < 3u) return false;
    uint32_t svr = read_reg(REG_SVR);
    write_reg(REG_SVR, (svr & ~(0xffu | (1u << 12))) | 0x100u | AETHER_LAPIC_SPURIOUS_VECTOR);
    write_reg(REG_TIMER, TIMER_MASK | AETHER_LAPIC_TIMER_VECTOR);
    write_reg(REG_DIVIDE, 3u);
    write_reg(REG_INITIAL, period);
    write_reg(REG_TIMER, TIMER_PERIODIC | AETHER_LAPIC_TIMER_VECTOR);
    return true;
}
