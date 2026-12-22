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
