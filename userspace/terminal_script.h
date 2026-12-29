#ifndef AETHER_TERMINAL_SCRIPT_H
#define AETHER_TERMINAL_SCRIPT_H

#include "terminal_core.h"
#include "terminal_env.h"

#define TERMINAL_SCRIPT_DEPTH_MAX 4u

struct terminal_script_frame {
    bool parent_active;
    bool condition;
    bool else_seen;
};

struct terminal_script_state {
    struct terminal_script_frame frames[TERMINAL_SCRIPT_DEPTH_MAX];
    unsigned depth;
    bool active;
};

static inline bool terminal_script_complete(const struct terminal_script_state *state) {
    return state && state->depth == 0;
}

enum terminal_script_line_result {
    TERMINAL_SCRIPT_ERROR = -1,
    TERMINAL_SCRIPT_HANDLED = 0,
    TERMINAL_SCRIPT_COMMAND = 1,
    TERMINAL_SCRIPT_SKIPPED = 2,
};

static inline bool terminal_script_keyword(const char *line, const char *keyword) {
    while (*line == ' ' || *line == '\t') ++line;
    size_t i = 0;
    while (keyword[i] && line[i] == keyword[i]) ++i;
    return keyword[i] == 0 &&
           (line[i] == 0 || line[i] == ' ' || line[i] == '\t');
}

static inline bool terminal_script_condition(const struct terminal_env *environment,
                                             char *words[], int argc, bool *value) {
    if (argc == 3 && terminal_env_equal(words[1], "defined")) {
        size_t n = terminal_env_length(words[2]);
        if (!n || n > TERMINAL_ENV_NAME_MAX ||
            !terminal_env_name_start(words[2][0])) return false;
        for (size_t i = 1; i < n; ++i)
            if (!terminal_env_name_char(words[2][i])) return false;
        *value = terminal_env_get(environment, words[2]) != 0;
        return true;
    }
    if (argc != 4 ||
        (!terminal_env_equal(words[2], "==") &&
         !terminal_env_equal(words[2], "!="))) return false;
    char left[TERMINAL_EXPANDED_MAX + 1u];
    char right[TERMINAL_EXPANDED_MAX + 1u];
    if (!terminal_env_expand(environment, words[1], left) ||
        !terminal_env_expand(environment, words[3], right)) return false;
    bool equal = terminal_env_equal(left, right);
    *value = terminal_env_equal(words[2], "==") ? equal : !equal;
    return true;
}

static inline bool terminal_script_condition_shape(char *words[], int argc) {
    if (argc == 3 && terminal_env_equal(words[1], "defined")) {
        size_t n = terminal_env_length(words[2]);
        if (!n || n > TERMINAL_ENV_NAME_MAX ||
            !terminal_env_name_start(words[2][0])) return false;
        for (size_t i = 1; i < n; ++i)
            if (!terminal_env_name_char(words[2][i])) return false;
        return true;
    }
    return argc == 4 && (terminal_env_equal(words[2], "==") ||
                         terminal_env_equal(words[2], "!="));
}

/* Parse only control lines. A non-control command is returned untouched for
   the regular terminal executor; inactive branches skip those commands. */
static inline enum terminal_script_line_result
terminal_script_step(struct terminal_script_state *state,
                     const struct terminal_env *environment, char *line) {
    if (!state || !environment || !line) return TERMINAL_SCRIPT_ERROR;
    bool is_if = terminal_script_keyword(line, "if");
    bool is_else = terminal_script_keyword(line, "else");
    bool is_fi = terminal_script_keyword(line, "fi");
    if (!is_if && !is_else && !is_fi)
        return state->active ? TERMINAL_SCRIPT_COMMAND : TERMINAL_SCRIPT_SKIPPED;

    char *words[TERMINAL_WORDS_MAX];
    int argc = terminal_words(line, words);
    if (argc < 0 || argc == 0) return TERMINAL_SCRIPT_ERROR;
    if (is_if) {
        if (state->depth == TERMINAL_SCRIPT_DEPTH_MAX ||
            !terminal_script_condition_shape(words, argc))
            return TERMINAL_SCRIPT_ERROR;
        bool condition = false;
        if (state->active &&
            !terminal_script_condition(environment, words, argc, &condition))
            return TERMINAL_SCRIPT_ERROR;
        state->frames[state->depth++] = (struct terminal_script_frame) {
            .parent_active = state->active,
            .condition = condition,
        };
        state->active = state->active && condition;
        return TERMINAL_SCRIPT_HANDLED;
    }
    if (argc != 1 || !state->depth) return TERMINAL_SCRIPT_ERROR;
    struct terminal_script_frame *frame = &state->frames[state->depth - 1u];
    if (is_else) {
        if (frame->else_seen) return TERMINAL_SCRIPT_ERROR;
        frame->else_seen = true;
        state->active = frame->parent_active && !frame->condition;
        return TERMINAL_SCRIPT_HANDLED;
    }
    state->active = frame->parent_active;
    --state->depth;
    return TERMINAL_SCRIPT_HANDLED;
}

#endif
