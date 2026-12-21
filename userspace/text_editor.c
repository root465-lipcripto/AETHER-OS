#include "include/aether.h"
#include "include/window_ui.h"
#include "editor_buffer.h"

#define ROWS 38u
#define COLS 156u
#define BG UINT32_C(0xff101923)
#define BAR UINT32_C(0xff20344d)
#define INK UINT32_C(0xffd8e3ef)
#define CURSOR UINT32_C(0xff64b5ff)

static struct aether_editor_buffer buffer;
static struct aether_window_client client;
static struct aether_window_reply reply;
static uint8_t input[AETHER_EDITOR_CAPACITY * 2 + 1], output[AETHER_EDITOR_CAPACITY * 2];
static char filename[AETHER_AFS_PATH_MAX + 1u];
static size_t name_length, top, left, old_row = SIZE_MAX;
static uint32_t window, window_width = 120, window_height = 120;
static const char *footer_message = "TAB COMMAND";
static bool navigation, confirm_quit, drawn;
static uint8_t cells[ROWS][COLS];

/* Lowercase forms for the small 3x5 window font. */
static const uint8_t lower[26][5] = {
    {0,3,5,5,3},{4,4,6,5,6},{0,3,4,4,3},{1,1,3,5,3},{0,2,7,4,3},
    {1,2,7,2,2},{0,3,5,3,1},{4,4,6,5,5},{2,0,2,2,2},{1,0,1,5,2},
    {4,5,6,5,5},{6,2,2,2,3},{0,0,7,7,5},{0,0,6,5,5},{0,2,5,5,2},
    {0,6,5,6,4},{0,3,5,3,1},{0,0,5,6,4},{0,3,6,1,6},{2,7,2,2,1},
    {0,0,5,5,3},{0,0,5,5,2},{0,0,5,7,5},{0,0,5,2,5},{0,5,5,3,1},
    {0,7,1,2,7}
};
static void punctuation(uint8_t c, uint8_t rows[5]) {
    static const struct { uint8_t c, rows[5]; } table[] = {
        {'!',{2,2,2,0,2}}, {'"',{5,5,0,0,0}}, {'#',{5,7,5,7,5}},
        {'$',{3,6,3,6,2}}, {'%',{5,1,2,4,5}}, {'&',{2,5,2,5,3}},
        {'\'',{2,2,0,0,0}}, {'(',{1,2,2,2,1}}, {')',{4,2,2,2,4}},
        {'*',{0,5,2,5,0}}, {'+',{0,2,7,2,0}}, {',',{0,0,0,2,4}},
        {';',{0,2,0,2,4}}, {'<',{1,2,4,2,1}}, {'=',{0,7,0,7,0}},
        {'>',{4,2,1,2,4}}, {'@',{2,5,7,4,3}}, {'[',{3,2,2,2,3}},
        {'\\',{4,4,2,1,1}}, {']',{6,2,2,2,6}}, {'^',{2,5,0,0,0}},
        {0x60,{4,2,0,0,0}}, {'{',{1,2,6,2,1}}, {'|',{2,2,2,2,2}},
        {'}',{4,2,3,2,4}}, {'~',{0,3,6,0,0}}
    };
    for (size_t i = 0; i < sizeof(table)/sizeof(table[0]); ++i)
        if (table[i].c == c) {
            for (unsigned r = 0; r < 5; ++r) rows[r] = table[i].rows[r];
            return;
        }
}
static bool fill(int32_t x, int32_t y, unsigned w, unsigned h, uint32_t color) {
    return aether_window_client_fill(&client, window, x, y, w, h, color, &reply);
}
static bool glyph(int32_t x, int32_t y, uint8_t c, uint32_t color) {
    uint8_t rows[5];
    if (c >= 'a' && c <= 'z') {
        for (unsigned i = 0; i < 5; ++i) rows[i] = lower[c - 'a'][i];
    } else if (c == '\t') {
        rows[0] = 0; rows[1] = 4; rows[2] = 7; rows[3] = 4; rows[4] = 0;
    } else {
        aether_window_ui_glyph((char)c, rows);
        if (c < '0' || (c > '9' && c < 'A') || (c > 'Z' && c < 'a') || c > 'z')
            punctuation(c, rows);
    }
    for (unsigned r = 0; r < 5; ++r) {
        unsigned col = 0;
        while (col < 3) {
            if (!(rows[r] & (1u << (2u - col)))) { ++col; continue; }
            unsigned first = col++;
            while (col < 3 && (rows[r] & (1u << (2u - col)))) ++col;
            if (!fill(x + (int32_t)first, y + (int32_t)r, col - first, 1, color)) return false;
        }
    }
    return true;
}
static bool label(int32_t x, int32_t y, const char *text, uint32_t color) {
    for (; *text; ++text, x += 4) if (!glyph(x, y, (uint8_t)*text, color)) return false;
    return true;
}
static bool footer(const char *message) {
    footer_message = message;
    return fill(0, window_height - 16, window_width, 16, BAR) &&
           label(6, (int32_t)window_height - 11, message, INK);
}
static bool draw(void) {
    size_t rows = (window_height - 41u) / 8u;
    size_t cols = (window_width - 12u) / 4u;
    if (rows > ROWS) rows = ROWS;
    if (cols > COLS) cols = COLS;
    size_t line, col;
    aether_editor_position(&buffer, &line, &col);
    size_t prev_top = top, prev_left = left;
    if (line < top) top = line;
    if (line >= top + rows) top = line - rows + 1;
    if (col < left) left = col;
    if (col >= left + cols) left = col - cols + 1;
    size_t row_cursor = line - top, col_cursor = col - left;
    bool moved_view = !drawn || top != prev_top || left != prev_left;
    for (size_t row = 0; row < rows; ++row) {
        uint8_t next[COLS];
        for (size_t c = 0; c < cols; ++c) next[c] = ' ';
        size_t at = aether_editor_line_start(&buffer, top + row), skip = left;
        while (at < buffer.length && buffer.data[at] != '\n' && skip) { ++at; --skip; }
        if (!skip) {
            for (size_t c = 0; c < cols && at < buffer.length && buffer.data[at] != '\n'; ++c)
                next[c] = buffer.data[at++];
        }
        bool changed = moved_view || row == old_row || row == row_cursor;
        for (size_t c = 0; c < cols; ++c) if (cells[row][c] != next[c]) changed = true;
        if (changed) {
            int32_t y = 25 + (int32_t)row * 8;
            if (!fill(4, y, window_width - 8u, 8, BG)) return false;
            for (size_t c = 0; c < cols; ++c) {
                cells[row][c] = next[c];
                if (next[c] != ' ' && !glyph(6 + (int32_t)c * 4, y + 1, next[c], INK)) return false;
            }
            if (row == row_cursor && !fill(6 + (int32_t)col_cursor * 4, y + 6, 3, 1, CURSOR)) return false;
        }
    }
    old_row = row_cursor; drawn = true;
    return true;
}
static bool save(void) {
    size_t n = aether_editor_encode(&buffer, output, sizeof(output));
    if (n == SIZE_MAX) return false;
    int64_t written = aether_syscall6(AETHER_SYS_AFS_PATH_WRITE, (uintptr_t)filename, name_length,
                                      (uintptr_t)output, n, 0, 0);
    if (written != (int64_t)n) return false;
    buffer.dirty = false; confirm_quit = false;
    aether_write("AETHER EDITOR SAVED\n", sizeof("AETHER EDITOR SAVED\n") - 1);
    return true;
}
int aether_main(void) {
    uint64_t parent = 0, sender = 0;
    if (aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&client.compositor, 8,
                     (uintptr_t)&parent) != 8 || !client.compositor) return 1;
    uint64_t path_length = 0;
    int64_t n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&path_length,
                             sizeof(path_length), (uintptr_t)&sender);
    if (n != sizeof(path_length) || sender != parent || !path_length ||
        path_length > AETHER_AFS_PATH_MAX) return 1;
    name_length = (size_t)path_length;
    for (size_t offset = 0; offset < name_length;) {
        size_t chunk = name_length - offset;
        if (chunk > 64u) chunk = 64u;
        n = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)(filename + offset),
                         chunk, (uintptr_t)&sender);
        if (n != (int64_t)chunk || sender != parent) return 1;
        offset += chunk;
    }
    filename[name_length] = 0;
    n = aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)filename, name_length, 0,
                         (uintptr_t)input, sizeof(input), 0);
    if (n == -AETHER_ENOENT) n = 0;
    if (n < 0 || !aether_editor_load(&buffer, input, (size_t)n)) {
        aether_write("AETHER EDITOR LOAD FAILED\n", sizeof("AETHER EDITOR LOAD FAILED\n") - 1);
        return 2;
    }
    if (!aether_window_client_open(&client, 80, 60, 120, 120, &window, &reply) ||
        !fill(0, 0, 120, 120, BG) || !fill(0, 0, 120, 20, BAR) ||
        !label(6, 3, "AETHER EDIT", INK)) return 3;
    char title[28];
    size_t shown = name_length < 27 ? name_length : 27;
    for (size_t i = 0; i < shown; ++i) title[i] = filename[i];
    title[shown] = 0;
    if (!label(6, 12, title, CURSOR) || !draw() || !footer("TAB COMMAND")) return 4;
    (void)aether_window_client_title(&client, window, "EDITOR", &reply);
    aether_write("AETHER EDITOR READY\n", sizeof("AETHER EDITOR READY\n") - 1);
    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 5;
        if (event.type == AETHER_WINDOW_EVENT_RESIZE) {
            window_width = event.code & 0xffffu;
            window_height = event.code >> 16;
            if (window_width < 120 || window_height < 120) {
                if (!aether_window_client_move(&client, window, 0, 0, &reply) ||
                    !aether_window_client_resize(&client, window, 120, 120, &reply) ||
                    !aether_window_client_move(&client, window, 80, 60, &reply)) return 8;
                window_width = window_height = 120;
            }
            if (!fill(0, 0, window_width, window_height, BG) ||
                !fill(0, 0, window_width, 20, BAR) ||
                !label(6, 3, "AETHER EDIT", INK)) return 6;
            char title[28];
            size_t shown = name_length < 27 ? name_length : 27;
            for (size_t i = 0; i < shown; ++i) title[i] = filename[i];
            title[shown] = 0;
            drawn = false;
            if (!label(6, 12, title, CURSOR) || !draw() || !footer(footer_message)) return 6;
            continue;
        }
        if (event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) {
            if (buffer.dirty && !confirm_quit) {
                navigation = true;
                confirm_quit = true;
                if (!footer("Q DISCARD CHANGES")) return 6;
                aether_write("AETHER EDITOR CLOSE CONFIRMATION REQUIRED\n",
                    sizeof("AETHER EDITOR CLOSE CONFIRMATION REQUIRED\n") - 1);
                continue;
            }
            if (!aether_window_client_close(&client, window, &reply)) return 7;
            aether_write("AETHER EDITOR CLOSED\n", sizeof("AETHER EDITOR CLOSED\n") - 1);
            return 0;
        }
        if (event.type != AETHER_WINDOW_EVENT_KEY) continue;
        uint32_t key = event.code;
        if (key == '\t') {
            navigation = !navigation; confirm_quit = false;
            if (!footer(navigation ? "HJKL X DEL S SAVE Q QUIT" : "TAB COMMAND")) return 6;
        } else if (navigation) {
            if (key == 'q') {
                if (buffer.dirty && !confirm_quit) {
                    confirm_quit = true;
                    if (!footer("Q DISCARD CHANGES")) return 6;
                    continue;
                }
                if (!aether_window_client_close(&client, window, &reply)) return 7;
                aether_write("AETHER EDITOR CLOSED\n", sizeof("AETHER EDITOR CLOSED\n") - 1);
                return 0;
            }
            confirm_quit = false;
            if (key == 's') {
                if (!footer(save() ? "SAVED" : "SAVE FAILED")) return 6;
            } else {
                if (key == 'h') aether_editor_move(&buffer, EDIT_LEFT);
                else if (key == 'l') aether_editor_move(&buffer, EDIT_RIGHT);
                else if (key == 'k') aether_editor_move(&buffer, EDIT_UP);
                else if (key == 'j') aether_editor_move(&buffer, EDIT_DOWN);
                else if (key == 'x') (void)aether_editor_delete(&buffer);
                if (!draw()) return 6;
            }
        } else {
            confirm_quit = false;
            if (key == '\r' || key == '\n') (void)aether_editor_insert(&buffer, '\n');
            else if (key == '\b' || key == 127) (void)aether_editor_backspace(&buffer);
            else if (key <= 126 && key >= 32) (void)aether_editor_insert(&buffer, (uint8_t)key);
            if (!draw()) return 6;
        }
    }
}
