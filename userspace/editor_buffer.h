#ifndef AETHER_EDITOR_BUFFER_H
#define AETHER_EDITOR_BUFFER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_EDITOR_CAPACITY 4096u
struct aether_editor_buffer {
    uint8_t data[AETHER_EDITOR_CAPACITY];
    size_t length, cursor;
    bool crlf, dirty;
};
enum aether_editor_move { EDIT_LEFT, EDIT_RIGHT, EDIT_UP, EDIT_DOWN, EDIT_HOME, EDIT_END };
bool aether_editor_load(struct aether_editor_buffer *b, const uint8_t *data, size_t length);
size_t aether_editor_encode(const struct aether_editor_buffer *b, uint8_t *out, size_t capacity);
void aether_editor_position(const struct aether_editor_buffer *b, size_t *line, size_t *column);
size_t aether_editor_line_start(const struct aether_editor_buffer *b, size_t line);
void aether_editor_move(struct aether_editor_buffer *b, enum aether_editor_move direction);
bool aether_editor_insert(struct aether_editor_buffer *b, uint8_t character);
bool aether_editor_backspace(struct aether_editor_buffer *b);
bool aether_editor_delete(struct aether_editor_buffer *b);
#endif
