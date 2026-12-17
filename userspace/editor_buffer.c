#include "editor_buffer.h"

static bool text_byte(uint8_t c) { return (c >= 32 && c <= 126) || c == '\n' || c == '\t'; }
bool aether_editor_load(struct aether_editor_buffer *b, const uint8_t *data, size_t length) {
    if (!b || (!data && length) || length > 2u * AETHER_EDITOR_CAPACITY) return false;
    bool lf = false, crlf = false;
    size_t normalized = 0;
    for (size_t i = 0; i < length; ++i) {
        if (++normalized > AETHER_EDITOR_CAPACITY) return false;
        if (data[i] == '\r') {
            if (++i == length || data[i] != '\n') return false;
            crlf = true;
        } else {
            if (!text_byte(data[i])) return false;
            if (data[i] == '\n') lf = true;
        }
    }
    if (lf && crlf) return false;
    b->length = b->cursor = 0; b->dirty = false; b->crlf = crlf;
    for (size_t i = 0; i < length; ++i) {
        if (data[i] == '\r') continue;
        b->data[b->length++] = data[i];
    }
    return true;
}
size_t aether_editor_encode(const struct aether_editor_buffer *b, uint8_t *out, size_t capacity) {
    size_t needed = b->length;
    if (b->crlf) for (size_t i = 0; i < b->length; ++i) if (b->data[i] == '\n') ++needed;
    if (needed > capacity || (!out && needed)) return SIZE_MAX;
    size_t at = 0;
    for (size_t i = 0; i < b->length; ++i) {
        if (b->crlf && b->data[i] == '\n') out[at++] = '\r';
        out[at++] = b->data[i];
    }
    return at;
}
void aether_editor_position(const struct aether_editor_buffer *b, size_t *line, size_t *column) {
    size_t l = 0, c = 0;
    for (size_t i = 0; i < b->cursor; ++i) {
        if (b->data[i] == '\n') { ++l; c = 0; }
        else ++c;
    }
    *line = l; *column = c;
}
size_t aether_editor_line_start(const struct aether_editor_buffer *b, size_t line) {
    size_t i = 0;
    while (i < b->length && line) if (b->data[i++] == '\n') --line;
    return i;
}
static size_t start_of(const struct aether_editor_buffer *b, size_t at) {
    while (at && b->data[at - 1] != '\n') --at;
    return at;
}
static size_t end_of(const struct aether_editor_buffer *b, size_t at) {
    while (at < b->length && b->data[at] != '\n') ++at;
    return at;
}
void aether_editor_move(struct aether_editor_buffer *b, enum aether_editor_move direction) {
    size_t start = start_of(b, b->cursor), end = end_of(b, b->cursor), col = b->cursor - start;
    switch (direction) {
    case EDIT_LEFT: if (b->cursor) --b->cursor; break;
    case EDIT_RIGHT: if (b->cursor < b->length) ++b->cursor; break;
    case EDIT_HOME: b->cursor = start; break;
    case EDIT_END: b->cursor = end; break;
    case EDIT_UP:
        if (start) {
            size_t prev = start_of(b, start - 1), length = start - 1 - prev;
            b->cursor = prev + (col < length ? col : length);
        }
        break;
    case EDIT_DOWN:
        if (end < b->length) {
            size_t next = end + 1, length = end_of(b, next) - next;
            b->cursor = next + (col < length ? col : length);
        }
        break;
    }
}
bool aether_editor_insert(struct aether_editor_buffer *b, uint8_t c) {
    if (!text_byte(c) || b->length == AETHER_EDITOR_CAPACITY) return false;
    for (size_t i = b->length; i > b->cursor; --i) b->data[i] = b->data[i - 1];
    b->data[b->cursor++] = c; ++b->length; b->dirty = true;
    return true;
}
bool aether_editor_delete(struct aether_editor_buffer *b) {
    if (b->cursor == b->length) return false;
    for (size_t i = b->cursor + 1; i < b->length; ++i) b->data[i - 1] = b->data[i];
    --b->length; b->dirty = true; return true;
}
bool aether_editor_backspace(struct aether_editor_buffer *b) {
    if (!b->cursor) return false;
    --b->cursor;
    return aether_editor_delete(b);
}
