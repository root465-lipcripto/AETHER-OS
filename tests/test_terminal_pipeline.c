#include "terminal_pipeline.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct terminal_plan p;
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
    puts("terminal pipeline parser tests passed");
    return 0;
}
