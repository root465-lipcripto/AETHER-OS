#include "terminal_pipeline.h"

enum token_kind { WORD, PIPE, INPUT, OUTPUT, APPEND, END, INVALID };

static enum token_kind token(const char **source, char **destination, char **word) {
    const char *s = *source;
    char *d = *destination;
    while (*s == ' ' || *s == '\t') ++s;
    if (!*s) { *source = s; return END; }
    if (*s == '|' || *s == '<' || *s == '>') {
        char c = *s++;
        enum token_kind kind = c == '|' ? PIPE : c == '<' ? INPUT : OUTPUT;
        if (c == '>' && *s == '>') { ++s; kind = APPEND; }
        if (*s == '|' || *s == '<' || *s == '>') return INVALID;
        *source = s;
        return kind;
    }
    *word = d;
    char quote = 0;
    while (*s) {
        char c = *s;
        if (!quote && (c == ' ' || c == '\t' || c == '|' || c == '<' || c == '>')) break;
        ++s;
        if (c == '\\') {
            if (!*s) return INVALID;
            *d++ = *s++;
        } else if (c == '\'' || c == '"') {
            if (!quote) quote = c;
            else if (quote == c) quote = 0;
            else *d++ = c;
        } else *d++ = c;
    }
    if (quote) return INVALID;
    *d++ = 0;
    *source = s; *destination = d;
    return WORD;
}

bool terminal_pipeline_parse(const char *line, struct terminal_plan *plan) {
    if (!line || !plan) return false;
    unsigned length = 0;
    while (line[length]) if (++length >= sizeof(plan->storage)) return false;
    for (unsigned i = 0; i < TERMINAL_STAGE_MAX; ++i) plan->stages[i].count = 0;
    plan->count = 1; plan->input_path = plan->output_path = 0;
    plan->append = plan->has_operators = false;
    const char *s = line;
    char *d = plan->storage;
    enum token_kind redirect = END;
    for (;;) {
        char *word = 0;
        enum token_kind kind = token(&s, &d, &word);
        if (kind == INVALID) return false;
        if (redirect != END) {
            if (kind != WORD || !*word) return false;
            if (redirect == INPUT) plan->input_path = word;
            else { plan->output_path = word; plan->append = redirect == APPEND; }
            redirect = END;
            continue;
        }
        if (kind == END) break;
        if (kind == PIPE) {
            plan->has_operators = true;
            if (!plan->stages[plan->count-1].count || plan->count == TERMINAL_STAGE_MAX ||
                plan->output_path) return false;
            ++plan->count;
        } else if (kind == INPUT || kind == OUTPUT || kind == APPEND) {
            plan->has_operators = true;
            if ((kind == INPUT && (plan->count != 1 || plan->input_path)) ||
                (kind != INPUT && plan->output_path)) return false;
            redirect = kind;
        } else {
            struct terminal_stage *stage = &plan->stages[plan->count-1];
            if (stage->count == TERMINAL_STAGE_WORDS) return false;
            stage->words[stage->count++] = word;
        }
    }
    return redirect == END && plan->stages[plan->count-1].count != 0;
}

static bool append_expanded_word(const struct terminal_env *environment,
                                 struct terminal_plan *plan, size_t *used,
                                 const char *source, char **destination) {
    char value[TERMINAL_EXPANDED_MAX + 1u];
    size_t length = 0;
    if (!terminal_env_expand(environment, source, value)) return false;
    while (value[length]) ++length;
    if (length + 1u > sizeof(plan->storage) - *used) return false;
    *destination = plan->storage + *used;
    for (size_t i = 0; i < length; ++i) plan->storage[(*used)++] = value[i];
    plan->storage[(*used)++] = 0;
    return true;
}

bool terminal_pipeline_expand(const struct terminal_plan *source,
                              const struct terminal_env *environment,
                              struct terminal_plan *expanded) {
    if (!source || !environment || !expanded || source == expanded ||
        source->count == 0 || source->count > TERMINAL_STAGE_MAX) return false;
    expanded->count = source->count;
    expanded->append = source->append;
    expanded->has_operators = source->has_operators;
    expanded->input_path = expanded->output_path = 0;
    size_t used = 0;
    for (unsigned stage = 0; stage < source->count; ++stage) {
        expanded->stages[stage].count = source->stages[stage].count;
        if (!source->stages[stage].count ||
            source->stages[stage].count > TERMINAL_STAGE_WORDS) return false;
        for (unsigned word = 0; word < source->stages[stage].count; ++word)
            if (!append_expanded_word(environment, expanded, &used,
                                      source->stages[stage].words[word],
                                      &expanded->stages[stage].words[word]))
                return false;
    }
    if (source->input_path &&
        !append_expanded_word(environment, expanded, &used, source->input_path,
                              &expanded->input_path)) return false;
    if (source->output_path &&
        !append_expanded_word(environment, expanded, &used, source->output_path,
                              &expanded->output_path)) return false;
    return true;
}
