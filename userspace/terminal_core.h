#ifndef AETHER_TERMINAL_CORE_H
#define AETHER_TERMINAL_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include "include/aether.h"

#define TERMINAL_INPUT_MAX 255u
#define TERMINAL_WORDS_MAX (AETHER_TASK_ARGS_MAX + 1u)

struct terminal_caret_blink {
    uint64_t changed_at;
    bool visible;
};

/* Advance a terminal caret blink without depending on wall-clock time. */
static inline bool terminal_caret_blink_tick(struct terminal_caret_blink *caret,
                                             uint64_t now, uint64_t interval) {
    if (!caret || !interval || now - caret->changed_at < interval) return false;
    caret->changed_at = now;
    caret->visible = !caret->visible;
    return true;
}

/* Resolve a path against an absolute working directory. AFS accepts at most
   16 components of 56 bytes each. The root is represented by a single slash. */
static inline bool terminal_path(const char *cwd, const char *path,
                                 char out[AETHER_AFS_PATH_MAX + 1u]) {
    if (!cwd || !path || !*path || cwd[0] != '/') return false;
    size_t n = 1, depth = 0;
    out[0] = '/'; out[1] = 0;
    for (unsigned part = 0; part < 2; ++part) {
        const char *s = part == 0 ? (path[0] == '/' ? "/" : cwd) : path;
        while (*s) {
            while (*s == '/') ++s;
            if (!*s) break;
            const char *start = s;
            size_t len = 0;
            while (*s && *s != '/') {
                if ((unsigned char)*s < 32 || (unsigned char)*s == 127) return false;
                ++s; ++len;
            }
            if (len == 1 && start[0] == '.') continue;
            if (len == 2 && start[0] == '.' && start[1] == '.') {
                if (n > 1) {
                    while (n > 1 && out[n - 1] != '/') --n;
                    if (n > 1) --n;
                    --depth;
                    out[n] = 0;
                }
                continue;
            }
            if (len > 56 || depth >= 16 || n + (n > 1) + len > AETHER_AFS_PATH_MAX)
                return false;
            if (n > 1) out[n++] = '/';
            for (size_t i = 0; i < len; ++i) out[n++] = start[i];
            out[n] = 0; ++depth;
        }
    }
    return true;
}

/* Split in place. Quotes group words, and backslash escapes the next byte. */
static inline int terminal_words(char *line, char *words[TERMINAL_WORDS_MAX]) {
    size_t r = 0, w = 0;
    unsigned count = 0;
    while (line[r]) {
        while (line[r] == ' ' || line[r] == '\t') ++r;
        if (!line[r]) break;
        if (count == TERMINAL_WORDS_MAX) return -1;
        words[count++] = &line[w];
        char quote = 0;
        while (line[r]) {
            char c = line[r++];
            if (!quote && (c == ' ' || c == '\t')) break;
            if (c == '\\') {
                if (!line[r]) return -1;
                line[w++] = line[r++];
            } else if (c == '\'' || c == '"') {
                if (!quote) quote = c;
                else if (quote == c) quote = 0;
                else line[w++] = c;
            } else line[w++] = c;
        }
        if (quote) return -1;
        line[w++] = 0;
    }
    return (int)count;
}

#endif
