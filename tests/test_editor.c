#include "editor_buffer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    struct aether_editor_buffer b;
    uint8_t out[2 * AETHER_EDITOR_CAPACITY], full[AETHER_EDITOR_CAPACITY];
    size_t line, column;
    const uint8_t crlf[] = "abc\r\nxy\r\n";
    assert(aether_editor_load(&b, crlf, sizeof(crlf) - 1));
    assert(b.crlf && !b.dirty && b.length == 7);
    assert(aether_editor_encode(&b, out, sizeof(out)) == sizeof(crlf) - 1);
    assert(!memcmp(out, crlf, sizeof(crlf) - 1));
    assert(aether_editor_encode(&b, out, 2) == SIZE_MAX);
    aether_editor_move(&b, EDIT_END);
    aether_editor_position(&b, &line, &column);
    assert(line == 0 && column == 3);
    aether_editor_move(&b, EDIT_DOWN);
    aether_editor_position(&b, &line, &column);
    assert(line == 1 && column == 2);
    assert(aether_editor_line_start(&b, 2) == 7);
    aether_editor_move(&b, EDIT_UP);
    assert(b.cursor == 2);
    assert(aether_editor_insert(&b, 'Z') && b.dirty);
    assert(aether_editor_backspace(&b));
    aether_editor_move(&b, EDIT_HOME);
    assert(!aether_editor_backspace(&b));
    assert(aether_editor_delete(&b));
    assert(aether_editor_encode(&b, out, sizeof(out)) == 8);
    assert(!memcmp(out, "bc\r\nxy\r\n", 8));
    assert(!aether_editor_load(&b, (const uint8_t *)"a\r\nb\n", 5));
    assert(!aether_editor_load(&b, (const uint8_t *)"a\rb", 3));
    assert(!aether_editor_load(&b, (const uint8_t *)"a\0b", 3));
    memset(full, 'a', sizeof(full));
    assert(aether_editor_load(&b, full, sizeof(full)));
    assert(!aether_editor_insert(&b, 'b'));
    aether_editor_move(&b, EDIT_END);
    assert(!aether_editor_delete(&b) && aether_editor_backspace(&b));
    assert(aether_editor_insert(&b, '\n'));
    assert(!aether_editor_insert(&b, 0x80));
    assert(aether_editor_load(&b, NULL, 0));
    assert(aether_editor_encode(&b, NULL, 0) == 0);
    for (size_t i = 0; i < AETHER_EDITOR_CAPACITY; ++i) {
        out[2 * i] = '\r'; out[2 * i + 1] = '\n';
    }
    assert(aether_editor_load(&b, out, sizeof(out)) && b.crlf);
    assert(b.length == AETHER_EDITOR_CAPACITY);
    assert(aether_editor_encode(&b, out, sizeof(out)) == sizeof(out));
    puts("editor buffer tests passed");
    return 0;
}
