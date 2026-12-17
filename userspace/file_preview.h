#ifndef AETHER_FILE_PREVIEW_H
#define AETHER_FILE_PREVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_PREVIEW_ROWS 7u
#define AETHER_PREVIEW_COLUMNS 38u
#define AETHER_PREVIEW_READ_SIZE 512u

struct aether_preview_page {
    char rows[AETHER_PREVIEW_ROWS][AETHER_PREVIEW_COLUMNS + 1u];
    size_t consumed;
};

static inline bool aether_preview_is_binary(const uint8_t *data, size_t length) {
    for (size_t i = 0; i < length; ++i)
        if ((data[i] < 32u && data[i] != '\n' && data[i] != '\r' && data[i] != '\t') ||
            data[i] > 126u) return true;
    return false;
}

/* Each page reports the exact number of source bytes it displayed. */
static inline void aether_preview_format(const uint8_t *data, size_t length, bool binary,
                                         struct aether_preview_page *page) {
    static const char hex[] = "0123456789ABCDEF";
    for (size_t row = 0; row < AETHER_PREVIEW_ROWS; ++row) page->rows[row][0] = 0;
    page->consumed = 0;
    if (!data) return;
    size_t row = 0, column = 0;
    while (page->consumed < length && row < AETHER_PREVIEW_ROWS) {
        uint8_t byte = data[page->consumed];
        if (binary) {
            if (column + 3u > AETHER_PREVIEW_COLUMNS) {
                page->rows[row][column] = 0;
                ++row;
                column = 0;
                continue;
            }
            page->rows[row][column++] = hex[byte >> 4];
            page->rows[row][column++] = hex[byte & 15u];
            page->rows[row][column++] = ' ';
        } else if (byte == '\r') {
            ++page->consumed;
            continue;
        } else if (byte == '\n') {
            page->rows[row][column] = 0;
            ++row;
            column = 0;
            ++page->consumed;
            continue;
        } else {
            if (column == AETHER_PREVIEW_COLUMNS) {
                page->rows[row][column] = 0;
                ++row;
                column = 0;
                continue;
            }
            page->rows[row][column++] = byte == '\t' ? ' ' :
                byte >= 32u && byte <= 126u ? (char)byte : '?';
        }
        page->rows[row][column] = 0;
        ++page->consumed;
    }
}

#endif
