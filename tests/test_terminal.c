#include "terminal_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void path_is(const char *cwd, const char *path, const char *expected) {
    char result[AETHER_AFS_PATH_MAX + 1];
    assert(terminal_path(cwd, path, result));
    assert(strcmp(result, expected) == 0);
}
int main(void) {
    struct terminal_caret_blink caret = {.changed_at = UINT64_MAX - 10u, .visible = true};
    assert(!terminal_caret_blink_tick(&caret, UINT64_MAX - 5u, 10u));
    assert(terminal_caret_blink_tick(&caret, 4u, 10u));
    assert(!caret.visible && caret.changed_at == 4u);
    assert(!terminal_caret_blink_tick(&caret, 13u, 10u));
    assert(terminal_caret_blink_tick(&caret, 14u, 10u));
    assert(caret.visible && caret.changed_at == 14u);
    assert(!terminal_caret_blink_tick(0, 20u, 10u));
    assert(!terminal_caret_blink_tick(&caret, 30u, 0));
    path_is("/", ".", "/");
    path_is("/", "../../a//b/./c/..", "/a/b");
    path_is("/one/two", "../three", "/one/three");
    path_is("/one/two", "/other", "/other");
    path_is("/one/two", "../../..", "/");
    char result[AETHER_AFS_PATH_MAX + 1];
    assert(!terminal_path("/", "", result));
    assert(!terminal_path("/", "bad\nname", result));
    char long_name[58];
    memset(long_name, 'a', 57); long_name[57] = 0;
    assert(!terminal_path("/", long_name, result));
    char line[] = "run hello 'two words' \"three four\" empty\\ word";
    char *words[TERMINAL_WORDS_MAX];
    assert(terminal_words(line, words) == 5);
    assert(!strcmp(words[0], "run") && !strcmp(words[1], "hello"));
    assert(!strcmp(words[2], "two words") && !strcmp(words[3], "three four"));
    assert(!strcmp(words[4], "empty word"));
    char broken[] = "echo 'unfinished";
    assert(terminal_words(broken, words) < 0);
    char empty[] = "echo ''";
    assert(terminal_words(empty, words) == 2 && !*words[1]);
    puts("terminal caret timing, path and command parsing tests passed");
}
