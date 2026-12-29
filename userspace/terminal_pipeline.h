#ifndef AETHER_TERMINAL_PIPELINE_H
#define AETHER_TERMINAL_PIPELINE_H

#include "include/aether.h"
#include "terminal_env.h"

#define TERMINAL_STAGE_MAX 4u
#define TERMINAL_STAGE_WORDS (AETHER_TASK_ARGS_MAX + 2u)

struct terminal_stage {
    char *words[TERMINAL_STAGE_WORDS];
    unsigned count;
};

/* Pointers in the plan refer to its own storage. Do not copy a parsed plan. */
struct terminal_plan {
    char storage[256];
    struct terminal_stage stages[TERMINAL_STAGE_MAX];
    unsigned count;
    char *input_path, *output_path;
    bool append, has_operators;
};

bool terminal_pipeline_parse(const char *line, struct terminal_plan *plan);
bool terminal_pipeline_expand(const struct terminal_plan *source,
                             const struct terminal_env *environment,
                             struct terminal_plan *expanded);

#endif
