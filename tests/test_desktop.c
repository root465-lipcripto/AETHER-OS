#include "desktop_settings.h"
#include "desktop_icons.h"
#include "desktop_taskbar.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    uint8_t bytes[AETHER_DESKTOP_CONFIG_MAX];
    for (unsigned theme = 0; theme < AETHER_DESKTOP_THEME_COUNT; ++theme) {
        for (unsigned motion = 0; motion < 2; ++motion) {
            struct aether_desktop_config input = {theme, motion != 0}, output = {99, false};
            size_t n = aether_desktop_config_encode(input, bytes, sizeof(bytes));
            assert(n && aether_desktop_config_parse(bytes, n, &output));
            assert(output.theme == theme && output.motion == input.motion);
            assert(!aether_desktop_config_parse(bytes, n - 1, &output));
            assert(!aether_desktop_config_encode(input, bytes, 2));
        }
    }
    struct aether_desktop_config config = {0, false};
    assert(aether_desktop_config_parse((const uint8_t *)"theme=amber\n", 12, &config));
    assert(config.theme == 2 && config.motion);
    assert(!aether_desktop_config_parse((const uint8_t *)"theme=unknown\n", 14, &config));
    assert(!aether_desktop_config_parse((const uint8_t *)"theme=slate\nextra\n", 18, &config));
    assert(!aether_desktop_config_encode((struct aether_desktop_config){3, true}, bytes, sizeof(bytes)));
    assert(aether_desktop_icon_at(8, 16) == 0 && aether_desktop_icon_at(47, 57) == 0);
    assert(aether_desktop_icon_at(48, 16) == -1 && aether_desktop_icon_at(8, 58) == -1);
    assert(aether_desktop_icon_at(12, 70) == 1 && aether_desktop_icon_at(12, 124) == 2);
    assert(aether_desktop_icon_at(12, 178) == 3 && aether_desktop_icon_at(12, 220) == -1 && aether_desktop_icon_at(12, 232) == 4 && aether_desktop_icon_at(12, 286) == 5);
    uint32_t resting = aether_desktop_icon_pixel(22, 23, -1, 2);
    assert(aether_desktop_icon_pixel(22, 23, 1, 2) == resting);
    if (!aether_icon_art_custom(0)) {
        assert(resting == aether_desktop_icon_art(0, 6, 3, 0));
        assert(resting != 0);
    }
    assert(aether_desktop_icon_pixel(8, 16, 0, 0) == UINT32_C(0xff64b5ff));
    assert(!aether_desktop_icon_art(-1, 0, 0, 0));
    assert(!aether_desktop_icon_art(AETHER_DESKTOP_ICON_COUNT, 0, 0, 0));
    assert(!aether_desktop_icon_art(0, -1, 0, 0));
    assert(!aether_desktop_icon_art(0, 0, AETHER_ICON_ART_HEIGHT, 0));
    for (int icon = 0; icon < AETHER_DESKTOP_ICON_COUNT; ++icon) {
        /* Imported artwork may have any number of frames, including one. */
        if (aether_icon_art_custom(icon)) continue;
        assert(aether_icon_frame_at(icon, 24) == 0);
        assert(aether_icon_frame_at(icon, 25) == 1);
        bool animated = false;
        bool changed[AETHER_DESKTOP_ICON_FRAMES] = {false};
        for (int y = aether_desktop_icon_y(icon); y < aether_desktop_icon_y(icon) + AETHER_DESKTOP_ICON_HEIGHT; ++y) {
            for (int x = AETHER_DESKTOP_ICON_X; x < AETHER_DESKTOP_ICON_X + AETHER_DESKTOP_ICON_WIDTH; ++x) {
                uint32_t rest = aether_desktop_icon_pixel(x, y, -1, 0);
                for (unsigned phase = 0; phase < AETHER_DESKTOP_ICON_FRAMES; ++phase) {
                    assert(aether_desktop_icon_pixel(x, y, -1, phase) == rest);
                    assert(aether_desktop_icon_pixel(x, y, (icon + 1) % AETHER_DESKTOP_ICON_COUNT, phase) == rest);
                    if (aether_desktop_icon_pixel(x, y, icon, phase) !=
                        aether_desktop_icon_pixel(x, y, icon, 0)) {
                        animated = true;
                        changed[phase] = true;
                    }
                    assert(aether_desktop_icon_pixel(x, y, icon, phase + AETHER_DESKTOP_ICON_FRAMES) ==
                           aether_desktop_icon_pixel(x, y, icon, phase));
                }
            }
        }
        assert(animated);
        for (unsigned phase = 1; phase < AETHER_DESKTOP_ICON_FRAMES; ++phase)
            assert(changed[phase]);
    }
    assert(aether_bar_window_at(92, 375) == 0);
    assert(aether_bar_window_at(207, 375) == 1);
    assert(aether_bar_window_at(561, 375) == -1);
    assert(aether_bar_window_at(92, 369) == -1);
    assert(aether_menu_app_at(13, 219) == 0);
    assert(aether_menu_app_at(13, 243) == 1);
    assert(aether_menu_app_at(13, 267) == 2);
    assert(aether_menu_app_at(13, 291) == 3);
    assert(aether_menu_app_at(13, 315) == 4);
    assert(aether_menu_app_at(13, 339) == 5);
    assert(aether_menu_app_at(13, 363) == -1);
    assert(aether_menu_visible_count("term") == 1);
    assert(aether_menu_app_for_row(0, "term") == 4);
    assert(aether_menu_app_at_query(13, 219, "term") == 4);
    assert(aether_menu_app_at_query(13, 243, "term") == -1);
    assert(aether_menu_visible_count("s") == 3);
    assert(aether_menu_app_for_row(0, "s") == 0);
    assert(aether_menu_app_for_row(1, "s") == 1);
    assert(aether_menu_app_for_row(2, "s") == 5);
    assert(aether_menu_move_selection(0, -1, "") == 5);
    assert(aether_menu_move_selection(4, 1, "") == 5);
    assert(aether_menu_move_selection(-1, 1, "term") == 4);
    assert(aether_menu_move_selection(4, 1, "term") == 4);
    assert(aether_menu_move_selection(0, 1, "missing") == -1);
    const char titles[4][17] = {"FILES", "SETTINGS", "EDITOR", "BROWSER"};
    assert(aether_bar_pixel(200, 370, false, -1, 0, 0, 0, titles, "12-31 12:34", "", -1) == 0xff42657du);
    assert(aether_bar_pixel(10, 290, true, 0, 0, 0, 0, titles, "12-31 12:34", "", 0) != 0);
    assert(aether_bar_pixel(10, 290, false, 0, 0, 0, 0, titles, "12-31 12:34", "", -1) == 0);
    assert(aether_bar_pixel(100, 395, false, -1, 1, 1, 4, titles, "12-31 12:34", "", -1) == 0xff7893a8u);
    assert(aether_bar_pixel(100, 395, false, -1, 1, 0, 0, titles, "12-31 12:34", "", -1) == 0xff80d6f4u);
    assert(aether_bar_text_pixel(581, 380, 580, 380, "12-31 12:34", 1) != 0);
    puts("desktop settings, icons and taskbar tests passed");
    return 0;
}
