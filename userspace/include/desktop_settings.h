#ifndef AETHER_DESKTOP_SETTINGS_H
#define AETHER_DESKTOP_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_DESKTOP_CONFIG_NAME "desktop.cfg"
#define AETHER_DESKTOP_CONFIG_MAX 32u
#define AETHER_DESKTOP_THEME_COUNT 3u
#define AETHER_DESKTOP_CONTROL_MAGIC UINT32_C(0x41535431)
#define AETHER_DESKTOP_CONTROL_INIT 1u
#define AETHER_DESKTOP_CONTROL_SETTINGS 2u
#define AETHER_DESKTOP_CONTROL_LAUNCH 3u

struct aether_desktop_control {
    uint32_t magic, operation;
    uint64_t task;
};
_Static_assert(sizeof(struct aether_desktop_control) == 16, "desktop control size");

static inline const char *aether_desktop_theme_text(unsigned theme) {
    static const char *const names[] = {"theme=slate\n", "theme=forest\n", "theme=amber\n"};
    return theme < AETHER_DESKTOP_THEME_COUNT ? names[theme] : NULL;
}
static inline size_t aether_desktop_theme_encode(unsigned theme, uint8_t *out, size_t capacity) {
    const char *s = aether_desktop_theme_text(theme);
    if (!s) return 0;
    size_t n = 0;
    while (s[n]) ++n;
    if (!out || n > capacity) return 0;
    for (size_t i = 0; i < n; ++i) out[i] = (uint8_t)s[i];
    return n;
}
static inline bool aether_desktop_theme_parse(const uint8_t *data, size_t length, unsigned *theme) {
    if (!data || !theme) return false;
    for (unsigned t = 0; t < AETHER_DESKTOP_THEME_COUNT; ++t) {
        const char *s = aether_desktop_theme_text(t);
        size_t i = 0;
        while (i < length && s[i] && data[i] == (uint8_t)s[i]) ++i;
        if (i == length && !s[i]) { *theme = t; return true; }
    }
    return false;
}
static inline uint32_t aether_desktop_theme_color(unsigned theme) {
    static const uint32_t colors[] = {UINT32_C(0xff0c131f), UINT32_C(0xff16362b), UINT32_C(0xff382514)};
    return colors[theme < AETHER_DESKTOP_THEME_COUNT ? theme : 0];
}
struct aether_desktop_config { unsigned theme; bool motion; };
static inline size_t aether_desktop_config_encode(struct aether_desktop_config config,
                                                  uint8_t *out, size_t capacity) {
    size_t n = aether_desktop_theme_encode(config.theme, out, capacity);
    const char *motion = config.motion ? "motion=on\n" : "motion=off\n";
    if (!n) return 0;
    size_t m = 0;
    while (motion[m]) ++m;
    if (m > capacity - n) return 0;
    for (size_t i = 0; i < m; ++i) out[n + i] = (uint8_t)motion[i];
    return n + m;
}
static inline bool aether_desktop_config_parse(const uint8_t *data, size_t length,
                                               struct aether_desktop_config *config) {
    if (!data || !config) return false;
    size_t first = 0;
    while (first < length && data[first++] != '\n') { }
    unsigned theme;
    if (!aether_desktop_theme_parse(data, first, &theme)) return false;
    bool motion = true;
    if (first < length) {
        static const char *const values[] = {"motion=off\n", "motion=on\n"};
        bool matched = false;
        for (unsigned v = 0; v < 2; ++v) {
            size_t i = 0;
            while (first + i < length && values[v][i] &&
                   data[first + i] == (uint8_t)values[v][i]) ++i;
            if (first + i == length && !values[v][i]) { motion = v != 0; matched = true; }
        }
        if (!matched) return false;
    }
    *config = (struct aether_desktop_config){theme, motion};
    return true;
}
#endif
