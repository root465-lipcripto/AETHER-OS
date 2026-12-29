#include "include/aether.h"
#include "include/desktop_settings.h"
#include "include/window_ui.h"

static struct aether_window_client client;
static struct aether_window_reply reply;
static uint32_t window, window_width = 120, window_height = 150;
static unsigned selected, saved;
static bool motion = true, saved_motion = true;
static struct aether_afs_space_info storage;
static const char *const labels[] = {"1 SLATE", "2 FOREST", "3 AMBER"};

static bool fill(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t color) {
    return aether_window_client_fill(&client, window, (int32_t)x, (int32_t)y,
                                     w, h, color, &reply);
}
static bool label(unsigned x, unsigned y, const char *s, uint32_t color) {
    return aether_window_ui_text(&client, window, (int32_t)x, (int32_t)y,
                                s, color, 1, &reply);
}
static void decimal(uint64_t value, char *text) {
    char reverse[20];
    unsigned count = 0;
    do { reverse[count++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    for (unsigned i = 0; i < count; ++i) text[i] = reverse[count - 1u - i];
    text[count] = 0;
}
static void compact_blocks(uint64_t value, char text[8]) {
    static const char suffix[] = " KMGTPE";
    uint64_t divisor = 1;
    unsigned unit = 0;
    while (value / divisor >= 1000u && unit < 6u) {
        divisor *= 1000u;
        ++unit;
    }
    if (!unit) {
        decimal(value, text);
        return;
    }
    uint64_t whole = value / divisor;
    uint64_t tenth = (value % divisor) * 10u / divisor;
    char digits[21];
    decimal(whole, digits);
    unsigned n = 0;
    for (; digits[n]; ++n) text[n] = digits[n];
    text[n++] = '.';
    text[n++] = (char)('0' + tenth);
    text[n++] = suffix[unit];
    text[n] = 0;
}
static bool refresh_storage(void) {
    if (aether_call1(AETHER_SYS_AFS_SPACE, (uintptr_t)&storage) != 0 ||
        !storage.total_blocks || storage.free_blocks > storage.total_blocks ||
        storage.block_size != 4096u || storage.reserved) return false;
    return true;
}
static bool draw(const char *message) {
    char used[8], free_blocks[8], storage_line[24];
    compact_blocks(storage.total_blocks - storage.free_blocks, used);
    compact_blocks(storage.free_blocks, free_blocks);
    size_t at = 0;
    const char *parts[] = {"U ", used, " F ", free_blocks};
    for (unsigned p = 0; p < 4; ++p)
        for (const char *c = parts[p]; *c && at + 1u < sizeof(storage_line); ++c)
            storage_line[at++] = *c;
    storage_line[at] = 0;
    if (!fill(0, 0, window_width, window_height, 0xff101923u) || !fill(0, 0, window_width, 20, 0xff20344du) ||
        !label(6, 7, "DESKTOP SETTINGS", 0xffd8e3efu) ||
        !label(6, 26, "THEME", 0xffd8e3efu) ||
        !label(54, 26, motion ? "M ON" : "M OFF", 0xff64b5ffu)) return false;
    for (unsigned i = 0; i < AETHER_DESKTOP_THEME_COUNT; ++i) {
        unsigned y = 36 + 19 * i;
        if (!fill(4, y, 112, 17, selected == i ? 0xff285a9cu : 0xff20344du) ||
            !fill(8, y + 4, 12, 9, aether_desktop_theme_color(i)) ||
            !label(25, y + 6, labels[i], 0xffd8e3efu)) return false;
    }
    if (!label(6, 96, "AFS 4K BLOCKS", 0xff9ccbf0u) ||
        !label(6, 110, storage_line, 0xffd8e3efu)) return false;
    return fill(0, window_height - 16, window_width, 16, 0xff20344du) &&
        label(6, window_height - 11, message, 0xffd8e3efu);
}
static bool save_theme(void) {
    uint8_t data[AETHER_DESKTOP_CONFIG_MAX];
    size_t length = aether_desktop_config_encode(
        (struct aether_desktop_config){selected, motion}, data, sizeof(data));
    if (!length || aether_syscall6(AETHER_SYS_AFS_WRITE,
            (uintptr_t)AETHER_DESKTOP_CONFIG_NAME, sizeof(AETHER_DESKTOP_CONFIG_NAME) - 1,
            (uintptr_t)data, length, 0, 0) != (int64_t)length) return false;
    saved = selected; saved_motion = motion;
    struct aether_window_request request = {
        .operation = AETHER_WINDOW_SET_DESKTOP_CONFIG,
        .version = AETHER_WINDOW_PROTOCOL_VERSION,
        .window = window,
        .color = selected,
        .width = motion ? 1u : 0u,
    };
    return aether_window_client_request(&client, &request, &reply) && reply.status == 0;
}
int64_t aether_main(void) {
    if (!aether_window_client_connect(&client)) return 1;
    if (!refresh_storage()) {
        aether_write("AETHER SETTINGS STORAGE FAILED\n",
                     sizeof("AETHER SETTINGS STORAGE FAILED\n") - 1);
        return 2;
    }
    uint8_t config[AETHER_DESKTOP_CONFIG_MAX + 1];
    int64_t length = aether_syscall6(AETHER_SYS_AFS_READ,
        (uintptr_t)AETHER_DESKTOP_CONFIG_NAME, sizeof(AETHER_DESKTOP_CONFIG_NAME) - 1,
        0, (uintptr_t)config, sizeof(config), 0);
    if (length < 0 && length != -(int64_t)AETHER_ENOENT) {
        aether_write("AETHER SETTINGS ACCESS FAILED\n", sizeof("AETHER SETTINGS ACCESS FAILED\n") - 1);
        return 2;
    }
    struct aether_desktop_config parsed = {0, true};
    if (length > 0 && (size_t)length <= AETHER_DESKTOP_CONFIG_MAX)
        (void)aether_desktop_config_parse(config, (size_t)length, &parsed);
    selected = saved = parsed.theme;
    motion = saved_motion = parsed.motion;
    if (!aether_window_client_open(&client, 110, 80, window_width, window_height, &window, &reply) ||
        !draw("1-3 THEME M R S Q")) return 3;
    (void)aether_window_client_title(&client, window, "SETTINGS", &reply);
    aether_write("AETHER SETTINGS READY\n", sizeof("AETHER SETTINGS READY\n") - 1);
    aether_write("AETHER SETTINGS STORAGE READY\n",
                 sizeof("AETHER SETTINGS STORAGE READY\n") - 1);
    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 4;
        if (event.type == AETHER_WINDOW_EVENT_RESIZE) {
            window_width = event.code & 0xffffu;
            window_height = event.code >> 16;
            if (window_width < 120 || window_height < 150) {
                if (!aether_window_client_move(&client, window, 0, 0, &reply) ||
                    !aether_window_client_resize(&client, window, 120, 150, &reply) ||
                    !aether_window_client_move(&client, window, 110, 80, &reply)) return 7;
                window_width = 120;
                window_height = 150;
            }
            if (!draw("R REFRESH S SAVE Q")) return 5;
            continue;
        }
        if (event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) event.code = 'q';
        else if (event.type != AETHER_WINDOW_EVENT_KEY) continue;
        if (event.code >= '1' && event.code <= '3') {
            selected = event.code - '1';
            if (!draw(selected == saved && motion == saved_motion ? "CURRENT SETTINGS" : "S SAVE Q CLOSE")) return 5;
        } else if (event.code == 'm') {
            motion = !motion;
            if (!draw("S SAVE Q CLOSE")) return 5;
        } else if (event.code == 's') {
            bool ok = save_theme();
            if (!draw(ok ? "THEME APPLIED" : "SAVE/APPLY FAILED")) return 5;
            aether_write(ok ? "AETHER SETTINGS APPLIED\n" : "AETHER SETTINGS FAILED\n",
                         ok ? sizeof("AETHER SETTINGS APPLIED\n") - 1 : sizeof("AETHER SETTINGS FAILED\n") - 1);
        } else if (event.code == 'r') {
            bool ok = refresh_storage();
            if (!draw(ok ? "STORAGE REFRESHED" : "STORAGE QUERY FAILED")) return 5;
            aether_write(ok ? "AETHER SETTINGS STORAGE REFRESHED\n" :
                              "AETHER SETTINGS STORAGE FAILED\n",
                         ok ? sizeof("AETHER SETTINGS STORAGE REFRESHED\n") - 1 :
                              sizeof("AETHER SETTINGS STORAGE FAILED\n") - 1);
        } else if (event.code == 'q') {
            if (!aether_window_client_close(&client, window, &reply)) return 6;
            aether_write("AETHER SETTINGS CLOSED\n", sizeof("AETHER SETTINGS CLOSED\n") - 1);
            return 0;
        }
    }
}
