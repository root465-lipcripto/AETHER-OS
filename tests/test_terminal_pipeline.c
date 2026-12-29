#include "terminal_pipeline.h"
#include "terminal_env.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct terminal_plan p;
    struct terminal_plan expanded;
    struct terminal_env env = {0};
    char huge[TERMINAL_ENV_VALUE_MAX + 1u];
    assert(terminal_pipeline_parse("echo 'a|b' \\> | run stream copy >> 'a file'", &p));
    assert(p.has_operators && p.count == 2 && p.append);
    assert(p.stages[0].count == 3 && !strcmp(p.stages[0].words[1], "a|b"));
    assert(!strcmp(p.stages[0].words[2], ">"));
    assert(!strcmp(p.stages[1].words[1], "stream") && !strcmp(p.output_path, "a file"));
    assert(terminal_pipeline_parse("run stream copy<input>output", &p));
    assert(!strcmp(p.input_path, "input") && !strcmp(p.output_path, "output") && !p.append);
    assert(terminal_pipeline_parse("echo \"literal > text\"", &p) && !p.has_operators);
    assert(!terminal_pipeline_parse("run x |", &p));
    assert(!terminal_pipeline_parse("| run x", &p));
    assert(!terminal_pipeline_parse("run x >", &p));
    assert(!terminal_pipeline_parse("run x >> > file", &p));
    assert(!terminal_pipeline_parse("run x | run y < file", &p));
    assert(!terminal_pipeline_parse("run x > file | run y", &p));
    assert(!terminal_pipeline_parse("run x | run x | run x | run x | run x", &p));
    assert(!terminal_pipeline_parse("echo 'unfinished", &p));
    assert(terminal_env_set(&env, "DEST", "result file"));
    assert(terminal_env_set(&env, "VALUE", "a|b"));
    assert(terminal_pipeline_parse("echo $VALUE | run stream copy > \"$DEST\"", &p));
    assert(terminal_pipeline_expand(&p, &env, &expanded));
    assert(!strcmp(expanded.stages[0].words[1], "a|b"));
    assert(!strcmp(expanded.output_path, "result file"));
    assert(expanded.count == 2 && expanded.has_operators);
    assert(terminal_pipeline_parse("run stream count < \"$DEST\"", &p));
    assert(terminal_pipeline_expand(&p, &env, &expanded));
    assert(!strcmp(expanded.input_path, "result file"));
    assert(terminal_pipeline_parse("echo ${MISSING} | run stream copy", &p));
    assert(terminal_pipeline_expand(&p, &env, &expanded));
    assert(!strcmp(expanded.stages[0].words[1], ""));
    memset(huge, 'x', sizeof(huge) - 1u);
    huge[sizeof(huge) - 1u] = 0;
    assert(terminal_env_set(&env, "HUGE", huge));
    assert(terminal_pipeline_parse("echo $HUGE $HUGE | run stream copy", &p));
    assert(!terminal_pipeline_expand(&p, &env, &expanded));
    puts("terminal pipeline parser tests passed");
    return 0;
}
