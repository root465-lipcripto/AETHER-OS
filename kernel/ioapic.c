#include "ioapic.h"

#define REDIR_BASE 0x10u
#define DELIVERY_MASK (7u << 8)
#define REMOTE_IRR (1u << 14)
#define LOW_WRITABLE 0x0001afffu
#define HIGH_WRITABLE 0xff000000u
struct route { unsigned controller, pin; uint32_t low; };

static bool read_entry(const struct aether_ioapic_access *a, unsigned c, unsigned pin,
                       uint64_t *value) {
    uint32_t low, high;
    unsigned reg = REDIR_BASE + 2u * pin;
    if (!a->read(a->context, c, reg, &low) || !a->read(a->context, c, reg + 1u, &high))
        return false;
    *value = low | (uint64_t)high << 32;
    return true;
}
static bool write_entry(const struct aether_ioapic_access *a, unsigned c, unsigned pin,
                        uint64_t value) {
    unsigned reg = REDIR_BASE + 2u * pin;
    uint32_t low = (uint32_t)value, high = (uint32_t)(value >> 32);
    /* Mask before changing the destination or trigger mode. */
    uint32_t current;
    if (!a->read(a->context, c, reg, &current) ||
        !a->write(a->context, c, reg, current | AETHER_IOAPIC_MASK) ||
        !a->write(a->context, c, reg + 1u, high) ||
        !a->write(a->context, c, reg, low)) return false;
    uint64_t actual;
    return read_entry(a, c, pin, &actual) &&
        (((uint32_t)actual ^ low) & LOW_WRITABLE) == 0 &&
        (((uint32_t)(actual >> 32) ^ high) & HIGH_WRITABLE) == 0;
}
static bool restore(const struct aether_ioapic_access *a, const struct aether_ioapic_state *s) {
    bool ok = true;
    for (unsigned c = 0; c < s->count; ++c)
        for (unsigned pin = 0; pin < s->controllers[c].count; ++pin)
            if (s->controllers[c].modified[pin] &&
                !write_entry(a, c, pin, s->controllers[c].entries[pin])) ok = false;
    return ok;
}
static bool isa_route(const struct aether_acpi_topology *t,
                      const struct aether_ioapic_state *s, unsigned irq,
                      unsigned vector, struct route *r) {
    uint32_t gsi = irq;
    uint16_t flags = 0;
    bool found = false;
    for (unsigned i = 0; i < t->override_count; ++i) {
        const struct aether_acpi_override *o = &t->overrides[i];
        if (o->bus != 0 || o->source != irq) continue;
        if (found) return false;
        found = true; gsi = o->gsi; flags = o->flags;
    }
    unsigned polarity = flags & 3u, trigger = (flags >> 2) & 3u;
    if ((flags & ~15u) || polarity == 2 || trigger == 2) return false;
    uint32_t low = vector | (polarity == 3 ? 1u << 13 : 0) |
                            (trigger == 3 ? 1u << 15 : 0);
    for (unsigned c = 0; c < s->count; ++c) {
        const struct aether_ioapic_snapshot *snp = &s->controllers[c];
        if (gsi < snp->gsi_base || gsi - snp->gsi_base >= snp->count) continue;
        unsigned pin = gsi - snp->gsi_base;
        uint32_t old = (uint32_t)snp->entries[pin];
        /* Do not replace firmware NMI/SMI/INIT routes or a pending level IRQ. */
        unsigned delivery = (old & DELIVERY_MASK) >> 8;
        if (delivery == 2 || delivery == 4 || delivery == 5)
            return false;
        if (old & REMOTE_IRR) return false;
        *r = (struct route){c, pin, low};
        return true;
    }
    return false;
}
enum aether_ioapic_result aether_ioapic_configure(
    const struct aether_acpi_topology *t, uint8_t destination,
    bool keyboard, bool mouse, const struct aether_ioapic_access *a,
    struct aether_ioapic_state *s) {
    if (!t || !a || !a->read || !a->write || !s || !t->ioapic_count ||
        t->ioapic_count > AETHER_ACPI_IOAPIC_MAX ||
        t->override_count > AETHER_ACPI_OVERRIDE_MAX || destination == 0xff)
        return AETHER_IOAPIC_UNAVAILABLE;
    s->count = 0;
    for (unsigned c = 0; c < t->ioapic_count; ++c) {
        uint32_t id, version;
        if (!a->read(a->context, c, 0, &id) || !a->read(a->context, c, 1, &version) ||
            (id >> 24) != t->ioapics[c].id || (version & 0xffu) < 0x10u)
            return AETHER_IOAPIC_UNAVAILABLE;
        unsigned count = ((version >> 16) & 0xffu) + 1u;
        uint32_t base = t->ioapics[c].gsi_base;
        if (count > AETHER_IOAPIC_PINS_MAX || base > UINT32_MAX - count)
            return AETHER_IOAPIC_UNAVAILABLE;
        for (unsigned p = 0; p < c; ++p) {
            const struct aether_ioapic_snapshot *prev = &s->controllers[p];
            if (base < prev->gsi_base + prev->count && prev->gsi_base < base + count)
                return AETHER_IOAPIC_UNAVAILABLE;
        }
        struct aether_ioapic_snapshot *snap = &s->controllers[c];
        snap->count = count; snap->gsi_base = base;
        for (unsigned pin = 0; pin < count; ++pin) {
            snap->modified[pin] = false;
            if (!read_entry(a, c, pin, &snap->entries[pin])) return AETHER_IOAPIC_UNAVAILABLE;
            uint32_t low = (uint32_t)snap->entries[pin];
            if (!(low & AETHER_IOAPIC_MASK) && (low & REMOTE_IRR))
                return AETHER_IOAPIC_UNAVAILABLE;
        }
        ++s->count;
    }
    struct route routes[3];
    unsigned n = 0;
    if (keyboard && !isa_route(t, s, 1, 33, &routes[n++])) return AETHER_IOAPIC_UNAVAILABLE;
    if (!isa_route(t, s, 4, 36, &routes[n++])) return AETHER_IOAPIC_UNAVAILABLE;
    if (mouse && !isa_route(t, s, 12, 44, &routes[n++])) return AETHER_IOAPIC_UNAVAILABLE;
    for (unsigned i = 0; i < n; ++i)
        for (unsigned j = 0; j < i; ++j)
            if (routes[i].controller == routes[j].controller && routes[i].pin == routes[j].pin)
                return AETHER_IOAPIC_UNAVAILABLE;
    for (unsigned c = 0; c < s->count; ++c) {
        for (unsigned pin = 0; pin < s->controllers[c].count; ++pin) {
            uint64_t old = s->controllers[c].entries[pin];
            unsigned delivery = ((uint32_t)old & DELIVERY_MASK) >> 8;
            /* Preserve firmware SMI, NMI and INIT delivery. */
            if (delivery == 2 || delivery == 4 || delivery == 5) continue;
            unsigned reg = REDIR_BASE + 2u * pin;
            s->controllers[c].modified[pin] = true;
            if (!a->write(a->context, c, reg, (uint32_t)old | AETHER_IOAPIC_MASK))
                goto rollback;
            uint32_t check;
            if (!a->read(a->context, c, reg, &check) || !(check & AETHER_IOAPIC_MASK))
                goto rollback;
        }
    }
    for (unsigned i = 0; i < n; ++i) {
        const struct route *r = &routes[i];
        s->controllers[r->controller].modified[r->pin] = true;
        if (!write_entry(a, r->controller, r->pin, r->low | (uint64_t)destination << 56))
            goto rollback;
    }
    return AETHER_IOAPIC_READY;
rollback:
    return restore(a, s) ? AETHER_IOAPIC_UNAVAILABLE : AETHER_IOAPIC_RESTORE_FAILED;
}
