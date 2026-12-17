#include "service_config.h"

static bool equal(const char *p, size_t n, const char *s) {
    size_t i = 0;
    while (s[i]) { if (i >= n || p[i] != s[i]) return false; ++i; }
    return i == n;
}

static bool copy_name(const char *p, size_t n, char *out) {
    if (!n || n > AETHER_SERVICE_NAME_MAX || equal(p, n, ".") || equal(p, n, ".."))
        return false;
    for (size_t j = 0; j < n; ++j) {
        if (p[j] == '/' || p[j] == ' ' || p[j] == '=') return false;
        out[j] = p[j];
    }
    out[n] = 0;
    return true;
}

bool aether_service_config_parse(const char *text, size_t length,
    struct aether_service_spec *out, size_t capacity, size_t *count) {
    if (!text || !out || !count || length > AETHER_SERVICE_CONFIG_MAX) return false;
    size_t pos = 0, used = 0;
    while (pos < length) {
        size_t end = pos;
        while (end < length && text[end] != '\n') ++end;
        size_t limit = end;
        if (limit > pos && text[limit - 1u] == '\r') --limit;
        if (limit == pos) { pos = end + 1u; continue; }
        if (used >= capacity) return false;
        struct aether_service_spec *s = &out[used];
        for (size_t i = 0; i < sizeof(*s); ++i) ((uint8_t *)s)[i] = 0;
        size_t field = 0, begin = pos;
        for (size_t i = pos; i <= limit; ++i) {
            if (i < limit && text[i] != '|') {
                if ((unsigned char)text[i] < 32u || (unsigned char)text[i] > 126u)
                    return false;
                continue;
            }
            size_t n = i - begin;
            if (field == 0) {
                size_t split = 0;
                while (split < n && text[begin + split] != '=') ++split;
                size_t image_start = split < n ? split + 1u : 0u;
                size_t image_length = n - image_start;
                if (!copy_name(text + begin, split, s->name) ||
                    !copy_name(text + begin + image_start, image_length, s->image)) return false;
                s->name_length = (uint32_t)split;
                s->image_length = (uint32_t)image_length;
                for (size_t j = 0; j < used; ++j)
                    if (out[j].name_length == split && equal(text + begin, split, out[j].name))
                        return false;
            } else if (field == 1) {
                if (equal(text + begin, n, "never")) s->policy = SERVICE_NEVER;
                else if (equal(text + begin, n, "on-failure")) s->policy = SERVICE_ON_FAILURE;
                else if (equal(text + begin, n, "always")) s->policy = SERVICE_ALWAYS;
                else return false;
            } else if (field == 2) {
                if (equal(text + begin, n, "none")) s->rights = 0;
                else if (equal(text + begin, n, "read")) s->rights = AETHER_TASK_RIGHT_AFS_READ;
                else if (equal(text + begin, n, "net")) s->rights = AETHER_TASK_RIGHT_NET;
                else if (equal(text + begin, n, "read+net"))
                    s->rights = AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_NET;
                else return false;
            } else {
                if (field - 3u >= AETHER_TASK_ARGS_MAX || n >= AETHER_TASK_ARG_SIZE)
                    return false;
                for (size_t j = 0; j < n; ++j) s->args.values[field - 3u][j] = text[begin + j];
                ++s->args.count;
            }
            ++field;
            begin = i + 1u;
        }
        if (field < 3u) return false;
        ++used;
        pos = end + 1u;
    }
    *count = used;
    return true;
}

bool aether_service_acl_parse(const char *text, size_t length,
    const struct aether_service_spec *specs, size_t count,
    uint8_t allowed[AETHER_SERVICE_MAX][AETHER_SERVICE_MAX]) {
    if (!text || !specs || !allowed || count > AETHER_SERVICE_MAX ||
        length > AETHER_SERVICE_CONFIG_MAX) return false;
    for (size_t i = 0; i < AETHER_SERVICE_MAX; ++i)
        for (size_t j = 0; j < AETHER_SERVICE_MAX; ++j) allowed[i][j] = 0;
    size_t pos = 0;
    while (pos < length) {
        size_t end = pos;
        while (end < length && text[end] != '\n') ++end;
        size_t limit = end;
        if (limit > pos && text[limit - 1u] == '\r') --limit;
        if (limit == pos) { pos = end + 1u; continue; }
        size_t separator = pos;
        while (separator < limit && text[separator] != '|') ++separator;
        if (separator == pos || separator + 1u >= limit) return false;
        size_t from = count, to = count;
        for (size_t i = 0; i < count; ++i) {
            if (specs[i].name_length == separator - pos &&
                equal(text + pos, separator - pos, specs[i].name)) from = i;
            if (specs[i].name_length == limit - separator - 1u &&
                equal(text + separator + 1u, limit - separator - 1u, specs[i].name)) to = i;
        }
        if (from == count || to == count || from == to || allowed[from][to]) return false;
        allowed[from][to] = 1;
        pos = end + 1u;
    }
    return true;
}
