#include "terminal_script.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static enum terminal_script_line_result step(struct terminal_script_state *state,
                                             const struct terminal_env *environment,
                                             const char *source) {
    char line[TERMINAL_INPUT_MAX + 1u];
    size_t n = strlen(source);
    assert(n <= TERMINAL_INPUT_MAX);
    memcpy(line, source, n + 1u);
    return terminal_script_step(state, environment, line);
}

int main(void) {
    struct terminal_env environment = {0};
    struct terminal_script_state state = {.active = true};
    assert(terminal_env_set(&environment, "MODE", "test"));
    assert(terminal_env_set(&environment, "FLAG", "yes"));
    assert(terminal_script_complete(&state));

    assert(step(&state, &environment, "if defined FLAG") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active && state.depth == 1 && !terminal_script_complete(&state));
    assert(step(&state, &environment, "echo selected") == TERMINAL_SCRIPT_COMMAND);
    assert(step(&state, &environment, "else") == TERMINAL_SCRIPT_HANDLED);
    assert(!state.active);
    assert(step(&state, &environment, "echo skipped") == TERMINAL_SCRIPT_SKIPPED);
    assert(step(&state, &environment, "fi") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active && terminal_script_complete(&state));

    assert(step(&state, &environment, "if $MODE == test") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active);
    assert(step(&state, &environment, "if $FLAG != no") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active && state.depth == 2);
    assert(step(&state, &environment, "else") == TERMINAL_SCRIPT_HANDLED);
    assert(!state.active);
    assert(step(&state, &environment, "fi") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active && state.depth == 1);
    assert(step(&state, &environment, "fi") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active && state.depth == 0);

    assert(step(&state, &environment, "if defined MISSING") == TERMINAL_SCRIPT_HANDLED);
    assert(!state.active);
    assert(step(&state, &environment, "if not a condition") == TERMINAL_SCRIPT_ERROR);
    assert(state.depth == 1 && !state.active);
    assert(step(&state, &environment, "else") == TERMINAL_SCRIPT_HANDLED);
    assert(state.active);
    assert(step(&state, &environment, "else") == TERMINAL_SCRIPT_ERROR);
    assert(step(&state, &environment, "fi") == TERMINAL_SCRIPT_HANDLED);
    assert(step(&state, &environment, "fi") == TERMINAL_SCRIPT_ERROR);

    puts("terminal script conditionals, nesting and skipped branches passed");
    return 0;
}
