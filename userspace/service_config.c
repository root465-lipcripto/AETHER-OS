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

static bool file_rights(const char *p, size_t n, uint32_t *rights) {
    size_t begin = 0;
    uint32_t value = 0;
    if (!n) return false;
    while (begin < n) {
        size_t end = begin;
        while (end < n && p[end] != '+') ++end;
        uint32_t right;
        size_t length = end - begin;
        if (equal(p + begin, length, "read")) right = AETHER_TASK_RIGHT_AFS_READ;
        else if (equal(p + begin, length, "write")) right = AETHER_TASK_RIGHT_AFS_WRITE;
        else if (equal(p + begin, length, "execute")) right = AETHER_TASK_RIGHT_AFS_EXECUTE;
        else if (equal(p + begin, length, "rename")) right = AETHER_TASK_RIGHT_AFS_RENAME;
        else if (equal(p + begin, length, "delete")) right = AETHER_TASK_RIGHT_AFS_DELETE;
        else return false;
        if (value & right) return false;
        value |= right;
        if (end < n && end + 1u == n) return false;
        begin = end + 1u;
    }
    *rights = value;
    return value != 0;
}

static bool parse_file_cap(const char *p, size_t n, struct aether_task_file_cap *cap) {
    if (n < 9u || !equal(p, 4, "cap:")) return false;
    size_t separator = 4;
    while (separator < n && p[separator] != ':') ++separator;
    if (separator == n || !copy_name(p + 4, separator - 4u, cap->name) ||
        !file_rights(p + separator + 1u, n - separator - 1u, &cap->rights)) return false;
    cap->name_length = (uint32_t)(separator - 4u);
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
                if (n >= 4u && equal(text + begin, 4, "cap:")) {
                    if (s->file_cap_count == AETHER_SERVICE_FILE_CAPS_MAX ||
                        !parse_file_cap(text + begin, n,
                                        &s->file_caps[s->file_cap_count])) return false;
                    for (uint32_t j = 0; j < s->file_cap_count; ++j)
                        if (s->file_caps[j].name_length == s->file_caps[s->file_cap_count].name_length &&
                            equal(s->file_caps[j].name,
                                  s->file_caps[j].name_length,
                                  s->file_caps[s->file_cap_count].name)) return false;
                    ++s->file_cap_count;
                } else {
                    if (s->args.count >= AETHER_TASK_ARGS_MAX || n >= AETHER_TASK_ARG_SIZE)
                        return false;
                    for (size_t j = 0; j < n; ++j)
                        s->args.values[s->args.count][j] = text[begin + j];
                    ++s->args.count;
                }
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
