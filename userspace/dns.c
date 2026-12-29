#include "dns.h"

struct dns_name { uint8_t bytes[255]; size_t length; };
static uint16_t get16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | get16(p + 2); }
static void put16(uint8_t *p, uint16_t n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static uint8_t lower(uint8_t c) { return c >= 'A' && c <= 'Z' ? (uint8_t)(c + ('a' - 'A')) : c; }
static void copy(uint8_t *d, const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
}
static bool equal(const struct dns_name *a, const struct dns_name *b) {
    if (a->length != b->length) return false;
    for (size_t i = 0; i < a->length; ++i) if (a->bytes[i] != b->bytes[i]) return false;
    return true;
}
static bool from_text(const char *text, struct dns_name *name) {
    if (!text || !*text) return false;
    size_t pos = 0;
    while (*text) {
        if (pos >= 254) return false;
        size_t label = pos++;
        while (*text && *text != '.') {
            uint8_t c = lower((uint8_t)*text++);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') ||
                pos >= 254 || pos - label > 63) return false;
            name->bytes[pos++] = c;
        }
        if (pos == label + 1) return false;
        name->bytes[label] = (uint8_t)(pos - label - 1);
        if (*text == '.') ++text;
    }
    name->bytes[pos++] = 0;
    name->length = pos;
    return true;
}
/* next is the first byte after the encoded name, including a compression pointer. */
static bool read_name(const uint8_t *p, size_t length, size_t *next, struct dns_name *name) {
    size_t at = *next, end = 0, pos = 0;
    unsigned jumps = 0;
    for (;;) {
        if (at >= length) return false;
        uint8_t n = p[at];
        if ((n & 0xc0u) == 0xc0u) {
            if (at + 1 >= length || ++jumps > 128) return false;
            size_t target = (size_t)(n & 0x3fu) << 8 | p[at + 1];
            if (target >= at || target < 12) return false;
            if (!end) end = at + 2;
            at = target;
            continue;
        }
        if (n & 0xc0u || at + 1u + n > length || pos + 1u + n > 255) return false;
        name->bytes[pos++] = n;
        ++at;
        if (!n) {
            name->length = pos;
            *next = end ? end : at;
            return true;
        }
        for (unsigned i = 0; i < n; ++i) name->bytes[pos++] = lower(p[at++]);
    }
}
size_t aether_dns_query_aaaa(const char *text, uint16_t id, uint8_t *out, size_t capacity) {
    struct dns_name name;
    const size_t opt_size = 11;
    if (!out || !from_text(text, &name) || capacity < 16 + name.length + opt_size) return 0;
    for (unsigned i = 0; i < 12; ++i) out[i] = 0;
    put16(out, id);
    put16(out + 2, 0x0100);
    put16(out + 4, 1);
    put16(out + 10, 1);
    copy(out + 12, name.bytes, name.length);
    put16(out + 12 + name.length, 28);
    put16(out + 14 + name.length, 1);
    size_t opt = 16 + name.length;
    out[opt] = 0;
    put16(out + opt + 1, 41);
    put16(out + opt + 3, AETHER_DNS_EDNS_UDP_PAYLOAD);
    out[opt + 5] = out[opt + 6] = out[opt + 7] = out[opt + 8] = 0;
    put16(out + opt + 9, 0);
    return opt + opt_size;
}
struct dns_record {
    struct dns_name owner;
    uint16_t type, class_code, size;
    uint32_t ttl;
    size_t data;
};
static bool read_record(const uint8_t *p, size_t length, size_t *offset, struct dns_record *r) {
    if (!read_name(p, length, offset, &r->owner) || length - *offset < 10) return false;
    const uint8_t *h = p + *offset;
    r->type = get16(h); r->class_code = get16(h + 2); r->ttl = get32(h + 4);
    r->size = get16(h + 8); r->data = *offset + 10;
    if (r->size > length - r->data) return false;
    *offset = r->data + r->size;
    if (r->class_code == 1 && r->type == 28 && r->size != 16) return false;
    if (r->class_code == 1 && r->type == 5) {
        size_t end = r->data;
        struct dns_name alias;
        if (!read_name(p, length, &end, &alias) || end != *offset) return false;
    }
    return true;
}
enum aether_dns_status aether_dns_parse_aaaa(const uint8_t *p, size_t length,
    const char *text, uint16_t id, struct aether_dns_answers *answers) {
    struct dns_name expected, question;
    if (!answers) return AETHER_DNS_INVALID;
    answers->count = 0; answers->ttl = 0;
    if (!p || length < 12 || length > AETHER_DNS_MAX_TCP_MESSAGE || !from_text(text, &expected))
        return AETHER_DNS_INVALID;
    uint16_t flags = get16(p + 2);
    if (get16(p) != id || !(flags & 0x8000u) || (flags & 0x7800u)) return AETHER_DNS_MISMATCH;
    if ((flags & 0x0040u) || get16(p + 4) != 1) return AETHER_DNS_INVALID;
    size_t offset = 12;
    if (!read_name(p, length, &offset, &question) || length - offset < 4) return AETHER_DNS_INVALID;
    if (!equal(&expected, &question) || get16(p + offset) != 28 || get16(p + offset + 2) != 1)
        return AETHER_DNS_MISMATCH;
    offset += 4;
    if (flags & 0x0200u) return AETHER_DNS_TRUNCATED;
    size_t answer_start = offset;
    unsigned count = get16(p + 6);
    unsigned authority_count = get16(p + 8), additional_count = get16(p + 10);
    unsigned total = count + authority_count + additional_count;
    struct dns_record record;
    bool have_opt = false;
    uint8_t extended_rcode = 0;
    for (unsigned i = 0; i < total; ++i) {
        if (!read_record(p, length, &offset, &record)) return AETHER_DNS_INVALID;
        bool in_additional = i >= count + authority_count;
        if (record.type != 41) continue;
        if (!in_additional || have_opt || record.owner.length != 1 || record.owner.bytes[0] != 0 ||
            record.class_code < 512 || ((record.ttl >> 16) & 0xffu) != 0)
            return AETHER_DNS_INVALID;
        size_t option = record.data, end = record.data + record.size;
        while (option < end) {
            if (end - option < 4) return AETHER_DNS_INVALID;
            size_t option_size = get16(p + option + 2);
            option += 4;
            if (option_size > end - option) return AETHER_DNS_INVALID;
            option += option_size;
        }
        have_opt = true;
        extended_rcode = (uint8_t)(record.ttl >> 24);
    }
    if (offset != length) return AETHER_DNS_INVALID;
    if (extended_rcode) return AETHER_DNS_SERVER_ERROR;
    if ((flags & 15u) == 3) return AETHER_DNS_NXDOMAIN;
    if (flags & 15u) return AETHER_DNS_SERVER_ERROR;
    uint32_t ttl = UINT32_MAX;
    for (unsigned depth = 0; depth <= AETHER_DNS_MAX_ALIASES; ++depth) {
        bool have_alias = false;
        struct dns_name alias;
        uint32_t alias_ttl = 0;
        offset = answer_start;
        for (unsigned i = 0; i < count; ++i) {
            if (!read_record(p, length, &offset, &record)) return AETHER_DNS_INVALID;
            if (record.class_code != 1 || !equal(&expected, &record.owner)) continue;
            if (record.type == 5) {
                size_t at = record.data;
                struct dns_name candidate;
                if (!read_name(p, length, &at, &candidate)) return AETHER_DNS_INVALID;
                if (have_alias && !equal(&alias, &candidate)) return AETHER_DNS_INVALID;
                if (!have_alias || record.ttl < alias_ttl) alias_ttl = record.ttl;
                alias = candidate; have_alias = true;
            } else if (record.type == 28) {
                if (answers->count < AETHER_DNS_MAX_ADDRESSES) {
                    copy(answers->addresses[answers->count++], p + record.data, 16);
                    if (record.ttl < ttl) ttl = record.ttl;
                }
            }
        }
        if (have_alias && answers->count) { answers->count = 0; return AETHER_DNS_INVALID; }
        if (answers->count) { answers->ttl = ttl; return AETHER_DNS_OK; }
        if (!have_alias) return AETHER_DNS_NO_DATA;
        if (depth == AETHER_DNS_MAX_ALIASES) return AETHER_DNS_ALIAS_LIMIT;
        if (alias_ttl < ttl) ttl = alias_ttl;
        expected = alias;
    }
    return AETHER_DNS_ALIAS_LIMIT;
}
