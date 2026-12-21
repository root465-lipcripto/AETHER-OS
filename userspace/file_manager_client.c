#include "include/aether.h"
#include "include/window_ui.h"
#include "file_preview.h"

#define FILE_MANAGER_WINDOW_X 40
#define FILE_MANAGER_WINDOW_Y 40
#define FILE_MANAGER_WINDOW_WIDTH 300u
#define FILE_MANAGER_WINDOW_HEIGHT 120u
#define FILE_MANAGER_MAX_FILES 64u
#define FILE_MANAGER_NAME_SIZE 57u
#define FILE_MANAGER_ROW_HEIGHT 16u
#define FILE_MANAGER_VISIBLE_ROWS visible_rows()
#define FILE_MANAGER_LIST_TOP 39u
#define PREVIEW_HISTORY 128u
#define FILE_MANAGER_PATH_SIZE 913u

static char names[FILE_MANAGER_MAX_FILES][FILE_MANAGER_NAME_SIZE];
static bool directories[FILE_MANAGER_MAX_FILES];
static char current_path[FILE_MANAGER_PATH_SIZE];
static size_t current_path_length;
static char list_buffer[4096];
static uint8_t preview_data[AETHER_PREVIEW_READ_SIZE];
static struct aether_preview_page preview_page;
static uint64_t preview_offsets[PREVIEW_HISTORY];
static size_t preview_depth;
static bool preview_open, preview_binary, preview_more, preview_error, left_down;
static bool renaming, deleting;
static char rename_name[FILE_MANAGER_NAME_SIZE];
static size_t rename_length;
static const char *dialog_error;
static uint32_t file_count, selected_file, first_visible, window_slot;
static uint32_t window_width = FILE_MANAGER_WINDOW_WIDTH, window_height = FILE_MANAGER_WINDOW_HEIGHT;
static uint32_t visible_rows(void) {
    return (window_height - FILE_MANAGER_LIST_TOP - 15u) / FILE_MANAGER_ROW_HEIGHT;
}
static struct aether_window_client client;
static struct aether_window_reply reply;
static bool navigate_directory(bool up);

static size_t text_length(const char *text) {
    size_t length = 0;
    while (text[length]) ++length;
    return length;
}

static bool entry_path(char *output, const char *name, size_t length) {
    size_t prefix = current_path_length ? current_path_length + 1u : 0u;
    if (prefix + length >= FILE_MANAGER_PATH_SIZE) return false;
    for (size_t i = 0; i < current_path_length; ++i) output[i] = current_path[i];
    if (prefix) output[current_path_length] = '/';
    for (size_t i = 0; i < length; ++i) output[prefix + i] = name[i];
    output[prefix + length] = 0;
    return true;
}

static void log_file(const char *prefix, const char *name) {
    aether_write(prefix, text_length(prefix));
    aether_write(name, text_length(name));
    aether_write("\n", 1);
}

static bool fill(int32_t x, int32_t y, uint32_t w, uint32_t h, uint32_t color) {
    return aether_window_client_buffer_fill(&client, window_slot, x, y, w, h, color, &reply);
}

/* Four glyphs fit in one window bitmap request. Present once after drawing. */
static bool text(int32_t x, int32_t y, const char *value, uint32_t color) {
    while (*value) {
        struct aether_window_bitmap bitmap = {
            .request = {.operation = AETHER_WINDOW_BITMAP,
                .version = AETHER_WINDOW_PROTOCOL_VERSION, .window = window_slot,
                .x = x, .y = y, .width = 16, .height = 5, .color = color}
        };
        bool any = false;
        for (unsigned glyph = 0; glyph < 4 && *value; ++glyph, ++value) {
            char c = *value;
            if (!(c == ' ' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ||
                  c == ':' || c == '/' || c == '?')) c = '?';
            uint8_t rows[5];
            aether_window_ui_glyph(c, rows);
            for (unsigned row = 0; row < 5; ++row) {
                if (rows[row]) any = true;
                bitmap.rows[row] |= (uint16_t)((uint16_t)rows[row] << (13u - glyph * 4u));
            }
        }
        if (any && !aether_window_client_bitmap(&client, &bitmap, &reply)) return false;
        x += 16;
    }
    return true;
}

static bool draw_offset(void) {
    static const char hex[] = "0123456789ABCDEF";
    char label[12] = {'A', 'T', ' '};
    uint64_t offset = preview_offsets[preview_depth - 1u];
    for (unsigned i = 0; i < 8; ++i)
        label[3 + i] = hex[(offset >> ((7u - i) * 4u)) & 15u];
    return text(216, 6, label, UINT32_C(0xff8fa3b8));
}

static bool draw_frame(void) {
    if (!fill(0, 0, window_width, window_height, UINT32_C(0xff101923)) ||
        !fill(0, 0, window_width, 20, UINT32_C(0xff20344d)) ||
        !text(6, 6, "AETHER FILES", UINT32_C(0xffffffff)) ||
        !text(136, 6, deleting ? "DELETE FILE" : renaming ? "RENAME FILE" :
              (preview_open ? (preview_binary ? "HEX PREVIEW" : "TEXT PREVIEW") : "PREVIEW"),
              UINT32_C(0xffffffff)) ||
        !text(6, 26, "J K RET R D Q", UINT32_C(0xff8fa3b8)) ||
        !text(136, 26, deleting ? "CONFIRM DELETE" : renaming ? "TYPE NEW NAME" :
              (preview_error ? "READ FAILED - RET TO RETRY" : "N NEXT  P PREV"),
              UINT32_C(0xff8fa3b8)) ||
        !fill(128, 20, 1, window_height - 35u, UINT32_C(0xff20344d))) return false;
    for (uint32_t row = 0; row < FILE_MANAGER_VISIBLE_ROWS; ++row) {
        uint32_t index = first_visible + row;
        int32_t y = (int32_t)(FILE_MANAGER_LIST_TOP + row * FILE_MANAGER_ROW_HEIGHT);
        if (index >= file_count) continue;
        char name[28];
        size_t length = text_length(names[index]);
        size_t shown = length > 27u ? 27u : length;
        for (size_t i = 0; i < shown; ++i) name[i] = names[index][i];
        if (length > 27u) name[24] = name[25] = name[26] = '.';
        else if (directories[index] && shown < 27u) name[shown++] = '/';
        name[shown] = 0;
        if (!fill(4, y, 112, FILE_MANAGER_ROW_HEIGHT - 1u,
                  index == selected_file ? UINT32_C(0xff285a9c) : UINT32_C(0xff182333)) ||
            !text(8, y + 5, name, index == selected_file ? UINT32_C(0xffffffff) : UINT32_C(0xffc5d0dc)))
            return false;
    }
    if (!file_count && !text(8, 44, "EMPTY", UINT32_C(0xff8fa3b8))) return false;
    if (deleting) {
        char shown[38];
        size_t length = text_length(names[selected_file]);
        size_t first = length > 36u ? 36u : length;
        for (size_t i = 0; i < first; ++i) shown[i] = names[selected_file][i];
        shown[first] = 0;
        if (!text(136, 42, shown, UINT32_C(0xffffffff)) ||
            !text(136, 51, names[selected_file] + first, UINT32_C(0xffffffff)) ||
            !text(136, 66, dialog_error ? dialog_error : "CANNOT BE UNDONE",
                  UINT32_C(0xffe2a498))) return false;
    } else if (renaming) {
        char shown[38];
        size_t start = rename_length > 35u ? rename_length - 35u : 0;
        size_t length = rename_length - start;
        for (size_t i = 0; i < length; ++i) shown[i] = rename_name[start + i];
        shown[length++] = '_';
        shown[length] = 0;
        if (!text(136, 42, shown, UINT32_C(0xffffffff)) ||
            !text(136, 57, dialog_error ? dialog_error : "BACKSPACE TO EDIT",
                  UINT32_C(0xff8fa3b8))) return false;
    } else if (preview_open) {
        if (!draw_offset()) return false;
        for (uint32_t row = 0; row < AETHER_PREVIEW_ROWS; ++row)
            if (!text(136, 39 + (int32_t)row * 9, preview_page.rows[row], UINT32_C(0xffdce7ef)))
                return false;
        if (!preview_page.consumed &&
            !text(136, 39, "EMPTY FILE", UINT32_C(0xff8fa3b8))) return false;
    } else {
        char shown[36];
        size_t n = current_path_length > 34u ? 34u : current_path_length;
        shown[0] = '/';
        for (size_t i = 0; i < n; ++i) shown[i + 1u] = current_path[i];
        shown[n + 1u] = 0;
        if (!text(136, 39, shown, UINT32_C(0xffdce7ef)) ||
            !text(136, 51, "ENTER OPEN  BKSP UP", UINT32_C(0xff8fa3b8))) return false;
    }
    int32_t footer_y = (int32_t)window_height - 15;
    return fill(0, footer_y, window_width, 15, UINT32_C(0xff20344d)) &&
        text(6, footer_y + 4, (renaming || deleting) ? "ESC CANCEL" : "Q CLOSE", UINT32_C(0xffffffff)) &&
        text(136, footer_y + 4, deleting ? "ENTER DELETE" : renaming ? "ENTER SAVE" : "P PREV", UINT32_C(0xffffffff)) &&
        text(200, footer_y + 4, (renaming || deleting) ? "" : "N NEXT", UINT32_C(0xffffffff)) &&
        aether_window_client_present(&client, window_slot, &reply);
}

static bool select_file(uint32_t index) {
    if (index >= file_count) return false;
    selected_file = index;
    preview_open = false;
    preview_error = false;
    preview_depth = 0;
    if (selected_file < first_visible) first_visible = selected_file;
    if (selected_file >= first_visible + FILE_MANAGER_VISIBLE_ROWS)
        first_visible = selected_file - FILE_MANAGER_VISIBLE_ROWS + 1u;
    return draw_frame();
}

static bool load_preview(uint64_t offset, bool first, bool *found) {
    char path[FILE_MANAGER_PATH_SIZE];
    if (!entry_path(path, names[selected_file], text_length(names[selected_file]))) return false;
    int64_t length = aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path, text_length(path),
        offset, (uintptr_t)preview_data, sizeof(preview_data), 0);
    if (length < 0 || (uint64_t)length > sizeof(preview_data)) {
        preview_error = true;
        aether_write("AETHER FILE MANAGER READ FAILED\n", sizeof("AETHER FILE MANAGER READ FAILED\n") - 1u);
        return false;
    }
    preview_error = false;
    *found = length != 0;
    if (!first && !*found) { preview_more = false; return true; }
    if (first) preview_binary = aether_preview_is_binary(preview_data, (size_t)length);
    aether_preview_format(preview_data, (size_t)length, preview_binary, &preview_page);
    preview_more = preview_page.consumed < (size_t)length || (size_t)length == sizeof(preview_data);
    preview_open = true;
    return true;
}

static bool open_preview(void) {
    bool found;
    if (!file_count) return true;
    if (directories[selected_file]) return navigate_directory(false);
    if (!load_preview(0, true, &found)) {
        preview_open = false;
        preview_depth = 0;
        return draw_frame();
    }
    preview_depth = 1;
    preview_offsets[0] = 0;
    if (!draw_frame()) return false;
    log_file("AETHER FILE MANAGER OPENED ", names[selected_file]);
    return true;
}

static bool page_preview(bool next) {
    if (!preview_open || !preview_depth) return true;
    bool found;
    if (next) {
        if (!preview_more || !preview_page.consumed) return true;
        uint64_t offset = preview_offsets[preview_depth - 1u] + preview_page.consumed;
        if (!load_preview(offset, false, &found)) return draw_frame();
        if (!found) return true;
        if (preview_depth == PREVIEW_HISTORY) {
            for (size_t i = 1; i < PREVIEW_HISTORY; ++i)
                preview_offsets[i - 1u] = preview_offsets[i];
            preview_offsets[PREVIEW_HISTORY - 1u] = offset;
        } else {
            preview_offsets[preview_depth++] = offset;
        }
    } else {
        if (preview_depth <= 1u) return true;
        if (!load_preview(preview_offsets[preview_depth - 2u], false, &found)) return draw_frame();
        --preview_depth;
    }
    if (!draw_frame()) return false;
    aether_write(next ? "AETHER FILE MANAGER NEXT\n" : "AETHER FILE MANAGER PREV\n",
                 next ? sizeof("AETHER FILE MANAGER NEXT\n") - 1u :
                        sizeof("AETHER FILE MANAGER PREV\n") - 1u);
    return true;
}

static bool load_directory(void) {
    const char *path = current_path_length ? current_path : "/";
    int64_t length = aether_syscall6(AETHER_SYS_AFS_PATH_LIST, (uintptr_t)path, text_length(path),
        (uintptr_t)list_buffer, sizeof(list_buffer), 0, 0);
    if (length < 0 || length > (int64_t)sizeof(list_buffer)) return false;
    file_count = 0;
    directories[0] = false;
    uint32_t name_length = 0;
    for (int64_t i = 0; i <= length; ++i) {
        if (i != length && list_buffer[i] != '\n') {
            if (file_count >= FILE_MANAGER_MAX_FILES) return false;
            if (list_buffer[i] == '/') {
                if (!name_length || i + 1 >= length || list_buffer[i + 1] != '\n') return false;
                directories[file_count] = true;
                continue;
            }
            if (name_length >= FILE_MANAGER_NAME_SIZE - 1u || directories[file_count])
                return false;
            names[file_count][name_length++] = list_buffer[i];
            continue;
        }
        if (!name_length) continue;
        names[file_count][name_length] = 0;
        ++file_count;
        name_length = 0;
        if (file_count < FILE_MANAGER_MAX_FILES) directories[file_count] = false;
    }
    return true;
}

static bool navigate_directory(bool up) {
    if (up) {
        if (!current_path_length) return true;
        while (current_path_length && current_path[current_path_length - 1u] != '/') --current_path_length;
        if (current_path_length) --current_path_length;
        current_path[current_path_length] = 0;
    } else {
        if (!file_count || !directories[selected_file]) return false;
        char next[FILE_MANAGER_PATH_SIZE];
        if (!entry_path(next, names[selected_file], text_length(names[selected_file]))) return false;
        current_path_length = text_length(next);
        for (size_t i = 0; i <= current_path_length; ++i) current_path[i] = next[i];
    }
    selected_file = first_visible = 0;
    preview_open = preview_error = false;
    preview_depth = 0;
    if (!load_directory()) return false;
    aether_write("AETHER FILE MANAGER DIRECTORY CHANGED\n",
                 sizeof("AETHER FILE MANAGER DIRECTORY CHANGED\n") - 1u);
    return draw_frame();
}

static bool begin_rename(void) {
    if (!file_count) return true;
    rename_length = text_length(names[selected_file]);
    for (size_t i = 0; i <= rename_length; ++i) rename_name[i] = names[selected_file][i];
    dialog_error = 0;
    renaming = true;
    log_file("AETHER FILE MANAGER RENAME STARTED ", names[selected_file]);
    return draw_frame();
}

static bool save_rename(void) {
    if (!rename_length) {
        dialog_error = "NAME IS EMPTY";
        return draw_frame();
    }
    char source[FILE_MANAGER_PATH_SIZE], destination[FILE_MANAGER_PATH_SIZE];
    if (!entry_path(source, names[selected_file], text_length(names[selected_file])) ||
        !entry_path(destination, rename_name, rename_length)) return false;
    int64_t result = aether_syscall6(AETHER_SYS_AFS_PATH_RENAME, (uintptr_t)source,
        text_length(source), (uintptr_t)destination, text_length(destination), 0, 0);
    if (result < 0) {
        dialog_error = result == -AETHER_EEXIST ? "NAME ALREADY EXISTS" :
            result == -AETHER_EACCES ? "PERMISSION DENIED" : "RENAME FAILED";
        aether_write("AETHER FILE MANAGER RENAME FAILED\n",
                     sizeof("AETHER FILE MANAGER RENAME FAILED\n") - 1u);
        return draw_frame();
    }
    log_file("AETHER FILE MANAGER RENAMED ", rename_name);
    renaming = preview_open = preview_error = false;
    preview_depth = 0;
    if (!load_directory()) return false;
    selected_file = first_visible = 0;
    for (uint32_t i = 0; i < file_count; ++i) {
        size_t n = text_length(names[i]);
        if (n != rename_length) continue;
        size_t j = 0;
        while (j < n && names[i][j] == rename_name[j]) ++j;
        if (j == n) {
            selected_file = i;
            if (i >= FILE_MANAGER_VISIBLE_ROWS) first_visible = i - FILE_MANAGER_VISIBLE_ROWS + 1u;
            break;
        }
    }
    return draw_frame();
}

static bool rename_key(uint32_t key) {
    if (key == 27u) {
        renaming = false;
        aether_write("AETHER FILE MANAGER RENAME CANCELLED\n",
                     sizeof("AETHER FILE MANAGER RENAME CANCELLED\n") - 1u);
    } else if (key == '\r' || key == '\n') {
        return save_rename();
    } else if (key == 8u || key == 127u) {
        if (rename_length) {
            --rename_length;
            while (rename_length && ((uint8_t)rename_name[rename_length] & 0xc0u) == 0x80u)
                --rename_length;
            rename_name[rename_length] = 0;
        }
    } else if (key >= 32u && key <= 126u && key != '/' &&
               rename_length < FILE_MANAGER_NAME_SIZE - 1u) {
        rename_name[rename_length++] = (char)key;
        rename_name[rename_length] = 0;
    } else return true;
    dialog_error = 0;
    return draw_frame();
}

static bool begin_delete(void) {
    if (!file_count) return true;
    deleting = true;
    dialog_error = 0;
    log_file("AETHER FILE MANAGER DELETE STARTED ", names[selected_file]);
    return draw_frame();
}

static bool confirm_delete(void) {
    const char *name = names[selected_file];
    char path[FILE_MANAGER_PATH_SIZE];
    if (!entry_path(path, name, text_length(name))) return false;
    int64_t result = aether_call2(AETHER_SYS_AFS_PATH_DELETE, (uintptr_t)path, text_length(path));
    if (result < 0) {
        dialog_error = result == -AETHER_EACCES ? "PERMISSION DENIED" :
                       result == -39 ? "DIRECTORY NOT EMPTY" : "DELETE FAILED";
        aether_write("AETHER FILE MANAGER DELETE FAILED\n",
                     sizeof("AETHER FILE MANAGER DELETE FAILED\n") - 1u);
        return draw_frame();
    }
    log_file("AETHER FILE MANAGER DELETED ", name);
    deleting = preview_open = preview_error = false;
    preview_depth = 0;
    if (!load_directory()) return false;
    if (!file_count) selected_file = first_visible = 0;
    else {
        if (selected_file >= file_count) selected_file = file_count - 1u;
        if (first_visible > selected_file) first_visible = selected_file;
        if (selected_file >= first_visible + FILE_MANAGER_VISIBLE_ROWS)
            first_visible = selected_file - FILE_MANAGER_VISIBLE_ROWS + 1u;
    }
    return draw_frame();
}

static bool delete_key(uint32_t key) {
    if (key == 27u) {
        deleting = false;
        aether_write("AETHER FILE MANAGER DELETE CANCELLED\n",
                     sizeof("AETHER FILE MANAGER DELETE CANCELLED\n") - 1u);
        return draw_frame();
    }
    if (key == '\r' || key == '\n') return confirm_delete();
    return true;
}

int64_t aether_main(void) {
    if (!aether_window_client_connect(&client) || !load_directory()) {
        aether_write("AETHER FILE MANAGER AFS ACCESS FAILED\n",
                     sizeof("AETHER FILE MANAGER AFS ACCESS FAILED\n") - 1u);
        return 1;
    }
    if (!aether_window_client_open(&client, FILE_MANAGER_WINDOW_X,
            FILE_MANAGER_WINDOW_Y, FILE_MANAGER_WINDOW_WIDTH,
            FILE_MANAGER_WINDOW_HEIGHT, &window_slot, &reply) || !draw_frame()) return 2;
    (void)aether_window_client_title(&client, window_slot, "FILES", &reply);
    aether_write("AETHER FILE MANAGER READY\n", sizeof("AETHER FILE MANAGER READY\n") - 1u);
    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 3;
        if (event.type == AETHER_WINDOW_EVENT_KEY ||
            event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) {
            bool close_requested = event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST;
            uint32_t key = close_requested ? 'q' : event.code;
            if (deleting && !close_requested) {
                if (!delete_key(key)) return 13;
                continue;
            }
            if (renaming && !close_requested) {
                if (!rename_key(key)) return 12;
                continue;
            }
            if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
            if (key == 'j' && selected_file + 1u < file_count) {
                if (!select_file(selected_file + 1u)) return 4;
            } else if (key == 'k' && selected_file > 0) {
                if (!select_file(selected_file - 1u)) return 5;
            } else if (key == '\r' || key == '\n') {
                if (!open_preview()) return 6;
            } else if (key == 8u || key == 127u) {
                if (!navigate_directory(true)) return 14;
            } else if (key == 'r') {
                if (!begin_rename()) return 12;
            } else if (key == 'd') {
                if (!begin_delete()) return 13;
            } else if (key == 'n' || key == 'p') {
                if (!page_preview(key == 'n')) return 10;
            } else if (key == 'q') {
                if (!aether_window_client_close(&client, window_slot, &reply)) return 7;
                aether_write("AETHER FILE MANAGER CLOSED\n",
                             sizeof("AETHER FILE MANAGER CLOSED\n") - 1u);
                return 0;
            }
        } else if (event.type == AETHER_WINDOW_EVENT_RESIZE) {
            uint32_t width = event.code & 0xffffu, height = event.code >> 16;
            if (width < FILE_MANAGER_WINDOW_WIDTH || height < FILE_MANAGER_WINDOW_HEIGHT) {
                if (!aether_window_client_move(&client, window_slot, 0, 0, &reply) ||
                    !aether_window_client_resize(&client, window_slot, FILE_MANAGER_WINDOW_WIDTH,
                        FILE_MANAGER_WINDOW_HEIGHT, &reply) ||
                    !aether_window_client_move(&client, window_slot, FILE_MANAGER_WINDOW_X,
                        FILE_MANAGER_WINDOW_Y, &reply)) return 11;
                width = FILE_MANAGER_WINDOW_WIDTH;
                height = FILE_MANAGER_WINDOW_HEIGHT;
            }
            window_width = width;
            window_height = height;
            if (selected_file >= first_visible + visible_rows())
                first_visible = selected_file - visible_rows() + 1u;
            if (!draw_frame()) return 11;
        } else if (event.type == AETHER_WINDOW_EVENT_MOUSE) {
            bool pressed = (event.buttons & 1u) && !left_down;
            left_down = (event.buttons & 1u) != 0;
            if (!pressed) continue;
            int32_t local_x = (int16_t)(event.code & 0xffffu);
            int32_t local_y = (int16_t)(event.code >> 16);
            if (renaming || deleting) {
                if (local_y >= (int32_t)window_height - 15 && local_y < (int32_t)window_height && local_x < 128) {
                    renaming = deleting = false;
                    if (!draw_frame()) return 12;
                } else if (local_y >= (int32_t)window_height - 15 && local_y < (int32_t)window_height && local_x >= 136 && local_x < 196) {
                    if (!(deleting ? confirm_delete() : save_rename())) return 12;
                }
                continue;
            }
            if (local_y >= (int32_t)window_height - 15 && local_y < (int32_t)window_height && local_x >= 136 && local_x < 184) {
                if (!page_preview(false)) return 10;
            } else if (local_y >= (int32_t)window_height - 15 && local_y < (int32_t)window_height && local_x >= 200 && local_x < 248) {
                if (!page_preview(true)) return 10;
            } else if (local_x >= 4 && local_x < 116 &&
                local_y >= (int32_t)FILE_MANAGER_LIST_TOP &&
                local_y < (int32_t)(FILE_MANAGER_LIST_TOP + FILE_MANAGER_VISIBLE_ROWS * FILE_MANAGER_ROW_HEIGHT)) {
                uint32_t index = first_visible +
                    (uint32_t)(local_y - (int32_t)FILE_MANAGER_LIST_TOP) / FILE_MANAGER_ROW_HEIGHT;
                if (index < file_count) {
                    if (index == selected_file) {
                        if (!open_preview()) return 6;
                    } else if (!select_file(index)) return 8;
                }
            }
        }
    }
}
