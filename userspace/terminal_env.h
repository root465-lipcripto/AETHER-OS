#ifndef AETHER_TERMINAL_ENV_H
#define AETHER_TERMINAL_ENV_H

#include <stdbool.h>
#include <stddef.h>

#define TERMINAL_ENV_COUNT 16u
#define TERMINAL_ENV_NAME_MAX 31u
#define TERMINAL_ENV_VALUE_MAX 127u
#define TERMINAL_EXPANDED_MAX 255u

struct terminal_env_entry {
    char name[TERMINAL_ENV_NAME_MAX + 1u];
    char value[TERMINAL_ENV_VALUE_MAX + 1u];
    bool used;
};

struct terminal_env { struct terminal_env_entry entries[TERMINAL_ENV_COUNT]; };

static inline bool terminal_env_name_start(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
static inline bool terminal_env_name_char(char c) {
    return terminal_env_name_start(c) || (c >= '0' && c <= '9');
}
static inline size_t terminal_env_length(const char *s) {
    size_t n = 0; while (s[n]) ++n; return n;
}
static inline bool terminal_env_equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; } return *a == *b;
}
static inline const char *terminal_env_get(const struct terminal_env *env, const char *name) {
    for (unsigned i = 0; i < TERMINAL_ENV_COUNT; ++i)
        if (env->entries[i].used && terminal_env_equal(env->entries[i].name, name))
            return env->entries[i].value;
    return 0;
}
static inline bool terminal_env_set(struct terminal_env *env, const char *name, const char *value) {
    size_t n = terminal_env_length(name), v = terminal_env_length(value);
    if (!n || n > TERMINAL_ENV_NAME_MAX || v > TERMINAL_ENV_VALUE_MAX ||
        !terminal_env_name_start(name[0])) return false;
    for (size_t i = 1; i < n; ++i) if (!terminal_env_name_char(name[i])) return false;
    struct terminal_env_entry *slot = 0;
    for (unsigned i = 0; i < TERMINAL_ENV_COUNT; ++i) {
        if (env->entries[i].used && terminal_env_equal(env->entries[i].name, name)) {
            slot = &env->entries[i]; break;
        }
        if (!env->entries[i].used && !slot) slot = &env->entries[i];
    }
    if (!slot) return false;
    for (size_t i = 0; i <= n; ++i) slot->name[i] = name[i];
    for (size_t i = 0; i <= v; ++i) slot->value[i] = value[i];
    slot->used = true;
    return true;
}
static inline bool terminal_env_unset(struct terminal_env *env, const char *name) {
    for (unsigned i = 0; i < TERMINAL_ENV_COUNT; ++i)
        if (env->entries[i].used && terminal_env_equal(env->entries[i].name, name)) {
            env->entries[i].used = false; env->entries[i].name[0] = 0;
            env->entries[i].value[0] = 0; return true;
        }
    return false;
}
/* Expand $NAME and ${NAME}; unknown names become empty. Invalid or oversized
   references fail instead of truncating a command. A lone '$' stays literal. */
static inline bool terminal_env_expand(const struct terminal_env *env, const char *src,
                                       char out[TERMINAL_EXPANDED_MAX + 1u]) {
    size_t w = 0;
    for (size_t r = 0; src[r];) {
        if (src[r] != '$' || (!terminal_env_name_start(src[r+1]) && src[r+1] != '{')) {
            if (w == TERMINAL_EXPANDED_MAX) return false;
            out[w++] = src[r++]; continue;
        }
        size_t begin, end;
        if (src[r+1] == '{') {
            begin = r + 2u; end = begin;
            if (!terminal_env_name_start(src[begin])) return false;
            while (terminal_env_name_char(src[end])) ++end;
            if (src[end] != '}') return false;
            r = end + 1u;
        } else {
            begin = r + 1u; end = begin;
            while (terminal_env_name_char(src[end])) ++end;
            r = end;
        }
        char name[TERMINAL_ENV_NAME_MAX + 1u]; size_t n = end - begin;
        if (n > TERMINAL_ENV_NAME_MAX) return false;
        for (size_t i = 0; i < n; ++i) name[i] = src[begin+i];
        name[n] = 0;
        const char *value = terminal_env_get(env, name);
        if (value) for (size_t i = 0; value[i]; ++i) {
            if (w == TERMINAL_EXPANDED_MAX) return false;
            out[w++] = value[i];
        }
    }
    out[w] = 0; return true;
}

#endif
