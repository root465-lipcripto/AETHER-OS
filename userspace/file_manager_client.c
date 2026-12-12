#include "include/aether.h"
#include "include/window_ui.h"

#define FILE_MANAGER_WINDOW_X 40
#define FILE_MANAGER_WINDOW_Y 40
#define FILE_MANAGER_WINDOW_WIDTH 120u
#define FILE_MANAGER_WINDOW_HEIGHT 120u
#define FILE_MANAGER_MAX_FILES 64u
#define FILE_MANAGER_NAME_SIZE 57u
#define FILE_MANAGER_ROW_HEIGHT 16u
#define FILE_MANAGER_VISIBLE_ROWS 4u
#define FILE_MANAGER_LIST_TOP 39u

static char names[FILE_MANAGER_MAX_FILES][FILE_MANAGER_NAME_SIZE];
static char list_buffer[4096];
static uint8_t file_sample[256];
static uint32_t file_count;
static uint32_t selected_file;
static uint32_t first_visible;
static uint32_t window_slot;
static struct aether_window_client client;
static struct aether_window_reply reply;

static size_t text_length(const char *text) {
    size_t length = 0;
    while (text[length] != '\0') ++length;
    return length;
}

static void log_file(const char *prefix, const char *name) {
    size_t name_length = 0;
    while (name[name_length] != '\0' && name_length < FILE_MANAGER_NAME_SIZE)
        ++name_length;
    aether_write(prefix, text_length(prefix));
    aether_write(name, name_length);
    aether_write("\n", 1);
}

static bool draw_row(uint32_t index) {
    uint32_t visible_row = index - first_visible;
    int32_t y = (int32_t)(FILE_MANAGER_LIST_TOP +
                          visible_row * FILE_MANAGER_ROW_HEIGHT);
    uint32_t background = index == selected_file ? UINT32_C(0xff285a9c) :
                                                   UINT32_C(0xff182333);
    uint32_t foreground = index == selected_file ? UINT32_C(0xffffffff) :
                                                   UINT32_C(0xffc5d0dc);
    char visible_name[28];
    size_t name_length = text_length(names[index]);
    size_t shown_length = name_length > 27u ? 27u : name_length;
    for (size_t i = 0; i < shown_length; ++i)
        visible_name[i] = names[index][i];
    if (name_length > 27u) {
        visible_name[24] = '.';
        visible_name[25] = '.';
        visible_name[26] = '.';
    }
    visible_name[shown_length] = '\0';
    if (!aether_window_client_fill(&client, window_slot, 4, y, 112,
            FILE_MANAGER_ROW_HEIGHT - 1u, background, &reply)) return false;
    return aether_window_ui_text(&client, window_slot, 8, y + 5,
        visible_name, foreground, 1, &reply);
}

static bool draw_frame(void) {
    if (!aether_window_client_fill(&client, window_slot, 0, 0,
            FILE_MANAGER_WINDOW_WIDTH, FILE_MANAGER_WINDOW_HEIGHT,
            UINT32_C(0xff101923), &reply)) return false;
    if (!aether_window_client_fill(&client, window_slot, 0, 0,
            FILE_MANAGER_WINDOW_WIDTH, 20, UINT32_C(0xff20344d), &reply))
        return false;
    if (!aether_window_ui_text(&client, window_slot, 6, 6, "AETHER FILES",
            UINT32_C(0xffffffff), 1, &reply)) return false;
    if (!aether_window_ui_text(&client, window_slot, 6, 26,
            "J K ENTER Q", UINT32_C(0xff8fa3b8), 1, &reply))
        return false;

    for (uint32_t row = 0; row < FILE_MANAGER_VISIBLE_ROWS; ++row) {
        uint32_t index = first_visible + row;
        int32_t y = (int32_t)(FILE_MANAGER_LIST_TOP + row *
                              FILE_MANAGER_ROW_HEIGHT);
        if (index < file_count) {
            if (!draw_row(index)) return false;
        } else if (!aether_window_client_fill(&client, window_slot, 4, y,
                       112, FILE_MANAGER_ROW_HEIGHT - 1u,
                       UINT32_C(0xff101923), &reply)) return false;
    }
    if (!aether_window_client_fill(&client, window_slot, 0, 105,
            FILE_MANAGER_WINDOW_WIDTH, 15, UINT32_C(0xff20344d), &reply) ||
        !aether_window_ui_text(&client, window_slot, 6, 109, "Q CLOSE",
            UINT32_C(0xffffffff), 1, &reply)) return false;
    return true;
}

static bool select_file(uint32_t index) {
    if (index >= file_count) return false;
    selected_file = index;
    if (selected_file < first_visible) first_visible = selected_file;
    if (selected_file >= first_visible + FILE_MANAGER_VISIBLE_ROWS)
        first_visible = selected_file - FILE_MANAGER_VISIBLE_ROWS + 1u;
    return draw_frame();
}

static bool read_selected_file(void) {
    const char *name = names[selected_file];
    size_t length = 0;
    while (name[length] != '\0') ++length;
    int64_t result = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name,
        length, 0, (uintptr_t)file_sample, sizeof(file_sample), 0);
    if (result < 0) {
        aether_write("AETHER FILE MANAGER READ FAILED\n",
                     sizeof("AETHER FILE MANAGER READ FAILED\n") - 1u);
        return false;
    }
    if (!aether_window_client_fill(&client, window_slot, 0, 105,
            FILE_MANAGER_WINDOW_WIDTH, 15, UINT32_C(0xff20344d), &reply) ||
        !aether_window_ui_text(&client, window_slot, 6, 109, "FILE READ OK",
            UINT32_C(0xffffffff), 2, &reply)) return false;
    log_file("AETHER FILE MANAGER OPENED ", name);
    return true;
}

static bool load_directory(void) {
    int64_t length = aether_syscall6(AETHER_SYS_AFS_LIST,
        (uintptr_t)list_buffer, sizeof(list_buffer), 0, 0, 0, 0);
    if (length <= 0 || length > (int64_t)sizeof(list_buffer)) return false;

    uint32_t name_length = 0;
    for (int64_t i = 0; i <= length; ++i) {
        if (i != length && list_buffer[i] != '\n') {
            if (name_length >= FILE_MANAGER_NAME_SIZE - 1u) return false;
            names[file_count][name_length++] = list_buffer[i];
            continue;
        }
        if (name_length == 0) continue;
        names[file_count][name_length] = '\0';
        if (++file_count == FILE_MANAGER_MAX_FILES && i < length) break;
        name_length = 0;
    }
    return file_count != 0;
}

static bool verify_read_only_access(void) {
    static const char probe[] = "AETHER FILE MANAGER MUST NOT WRITE\n";
    int64_t result = aether_syscall6(AETHER_SYS_AFS_WRITE,
        (uintptr_t)names[selected_file], text_length(names[selected_file]),
        (uintptr_t)probe, sizeof(probe) - 1u, 0, 0);
    if (result != -(int64_t)AETHER_EACCES) return false;
    aether_write("AETHER FILE MANAGER WRITE DENIED\n",
                 sizeof("AETHER FILE MANAGER WRITE DENIED\n") - 1u);
    return true;
}

int64_t aether_main(void) {
    if (!aether_window_client_connect(&client) || !load_directory()) {
        aether_write("AETHER FILE MANAGER AFS ACCESS FAILED\n",
                     sizeof("AETHER FILE MANAGER AFS ACCESS FAILED\n") - 1u);
        return 1;
    }
    if (!verify_read_only_access()) return 9;
    if (!aether_window_client_open(&client, FILE_MANAGER_WINDOW_X,
            FILE_MANAGER_WINDOW_Y, FILE_MANAGER_WINDOW_WIDTH,
            FILE_MANAGER_WINDOW_HEIGHT, &window_slot, &reply) || !draw_frame())
        return 2;
    aether_write("AETHER FILE MANAGER READY\n",
                 sizeof("AETHER FILE MANAGER READY\n") - 1u);

    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 3;
        if (event.type == AETHER_WINDOW_EVENT_KEY) {
            if (event.code == (uint32_t)'j' && selected_file + 1u < file_count) {
                if (!select_file(selected_file + 1u)) return 4;
            } else if (event.code == (uint32_t)'k' && selected_file > 0) {
                if (!select_file(selected_file - 1u)) return 5;
            } else if (event.code == (uint32_t)'\r' ||
                       event.code == (uint32_t)'\n') {
                if (!read_selected_file()) return 6;
            } else if (event.code == (uint32_t)'q') {
                if (!aether_window_client_close(&client, window_slot, &reply))
                    return 7;
                aether_write("AETHER FILE MANAGER CLOSED\n",
                             sizeof("AETHER FILE MANAGER CLOSED\n") - 1u);
                return 0;
            }
        } else if (event.type == AETHER_WINDOW_EVENT_MOUSE &&
                   (event.buttons & 1u) != 0) {
            int32_t local_y = event.y - (FILE_MANAGER_WINDOW_Y +
                (int32_t)AETHER_WINDOW_TITLEBAR_HEIGHT +
                (int32_t)AETHER_WINDOW_FRAME_BORDER);
            if (local_y >= (int32_t)FILE_MANAGER_LIST_TOP &&
                local_y < (int32_t)(FILE_MANAGER_LIST_TOP +
                    FILE_MANAGER_VISIBLE_ROWS * FILE_MANAGER_ROW_HEIGHT)) {
                uint32_t index = first_visible +
                    (uint32_t)(local_y - (int32_t)FILE_MANAGER_LIST_TOP) /
                    FILE_MANAGER_ROW_HEIGHT;
                if (index < file_count && !select_file(index)) return 8;
            }
        }
    }
}
