#include "terminal_env.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct terminal_env env = {0};
    char out[TERMINAL_EXPANDED_MAX + 1u];
    assert(terminal_env_set(&env, "USER", "Ryuji"));
    assert(terminal_env_set(&env, "GREETING", "hello AETHER"));
    assert(terminal_env_set(&env, "USER", "Sergio"));
    assert(terminal_env_expand(&env, "$GREETING, ${USER}!", out));
    assert(terminal_env_equal(out, "hello AETHER, Sergio!"));
    assert(terminal_env_expand(&env, "cost=$MISSING", out));
    assert(terminal_env_equal(out, "cost="));
    assert(terminal_env_expand(&env, "literal$", out));
    assert(terminal_env_equal(out, "literal$"));
    assert(!terminal_env_expand(&env, "${BROKEN", out));
    assert(!terminal_env_set(&env, "2BAD", "x"));
    assert(!terminal_env_set(&env, "TOO_LONG_VALUE", "12345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890"));
    assert(terminal_env_unset(&env, "USER"));
    assert(!terminal_env_get(&env, "USER"));
    assert(terminal_env_unset(&env, "GREETING"));
    for (unsigned i = 0; i < TERMINAL_ENV_COUNT; ++i) {
        char name[8] = {'V','A','R',(char)('A'+i),0};
        assert(terminal_env_set(&env, name, "ok"));
    }
    assert(!terminal_env_set(&env, "EXTRA", "no"));
    puts("terminal environment tests passed");
    return 0;
}
