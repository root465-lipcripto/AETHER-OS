#include "include/aether.h"
#include "include/window_client.h"

int64_t aether_main(void) {
    struct aether_window_client client = {0};
    struct aether_window_reply reply;
    uint32_t window = UINT32_MAX;
    if (!aether_window_client_connect(&client)) return 1;
    if (!aether_window_client_open(&client, 500, 200,
            AETHER_WINDOW_MAX_WIDTH, AETHER_WINDOW_MAX_HEIGHT, &window, &reply))
        return 2;
    if (!aether_window_client_fill(&client, window, 2, 3, 12, 8,
                                   UINT32_C(0xffff00ff), &reply)) return 3;
    if (!aether_window_client_move(&client, window, 320, 200, &reply)) return 4;
    if (!aether_window_client_fill(&client, window, 0,
            (int32_t)AETHER_WINDOW_MAX_HEIGHT - 1, 1, 1,
            UINT32_C(0xffffff00), &reply)) return 5;
    if (!aether_window_client_fill(&client, window,
            (int32_t)AETHER_WINDOW_MAX_WIDTH - 1, 0, 1, 1,
            UINT32_C(0xff00ffff), &reply)) return 6;
    if (!aether_window_client_fill(&client, window,
            (int32_t)AETHER_WINDOW_MAX_WIDTH - 8,
            (int32_t)AETHER_WINDOW_MAX_HEIGHT - 8, 1, 1,
            UINT32_C(0xffff5000), &reply)) return 7;

    (void)aether_window_client_title(&client, window, "DEMO", &reply);
    aether_write("AETHER USER COMPOSITOR WINDOW READY\n",
                 sizeof("AETHER USER COMPOSITOR WINDOW READY\n") - 1u);

    bool mouse_move_received = false;
    bool mouse_click_received = false;
    bool key_received = false;
    bool invalid_resize_checked = false;
    bool resize_request_done = false;
    bool currently_focused = false;
    bool focus_lost_seen = false;
    bool focus_gain_announced = false;
    while (!mouse_move_received || !mouse_click_received || !key_received) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 5;
        if (event.type == AETHER_WINDOW_EVENT_CLOSE_REQUEST) {
            (void)aether_window_client_close(&client, window, &reply);
            return 0;
        }
        if (event.type == AETHER_WINDOW_EVENT_FOCUS &&
            event.code == AETHER_WINDOW_FOCUS_GAINED) {
            currently_focused = true;
            if (focus_lost_seen) {
                aether_write("AETHER USER WINDOW FOCUS GAINED\n",
                             sizeof("AETHER USER WINDOW FOCUS GAINED\n") - 1u);
                focus_gain_announced = true;
                focus_lost_seen = false;
            }
        }
        if (event.type == AETHER_WINDOW_EVENT_FOCUS &&
            event.code == AETHER_WINDOW_FOCUS_LOST) {
            currently_focused = false;
            focus_lost_seen = true;
            focus_gain_announced = false;
            aether_write("AETHER USER WINDOW FOCUS LOST\n",
                         sizeof("AETHER USER WINDOW FOCUS LOST\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_MOUSE && event.delta_x > 0) {
            mouse_move_received = true;
        }
        if (event.type == AETHER_WINDOW_EVENT_MOUSE && event.wheel_delta > 0) {
            if (!aether_window_client_fill(&client, window, 40, 50, 1, 1,
                                           UINT32_C(0xff010203), &reply)) return 11;
        }
        if (event.type == AETHER_WINDOW_EVENT_MOUSE && (event.buttons & 1u) != 0) {
            if (mouse_move_received) {
                aether_write("AETHER USER WINDOW MOUSE MOVE RECEIVED\n",
                             sizeof("AETHER USER WINDOW MOUSE MOVE RECEIVED\n") - 1u);
            }
            if (currently_focused && !focus_gain_announced) {
                aether_write("AETHER USER WINDOW FOCUS GAINED\n",
                             sizeof("AETHER USER WINDOW FOCUS GAINED\n") - 1u);
                focus_gain_announced = true;
            }
            mouse_click_received = true;
            aether_write("AETHER USER WINDOW MOUSE LEFT RECEIVED\n",
                         sizeof("AETHER USER WINDOW MOUSE LEFT RECEIVED\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'z') {
            if (invalid_resize_checked) continue;
            aether_write("AETHER USER WINDOW KEY z RECEIVED\n",
                         sizeof("AETHER USER WINDOW KEY z RECEIVED\n") - 1u);
            struct aether_window_request invalid_request = {
                .operation = AETHER_WINDOW_RESIZE,
                .version = AETHER_WINDOW_PROTOCOL_VERSION,
                .window = window,
                .width = AETHER_WINDOW_MAX_WIDTH + 1u,
                .height = 90,
            };
            if (!aether_window_client_request(&client, &invalid_request, &reply) ||
                reply.status != -(int64_t)AETHER_EINVAL) return 8;
            invalid_resize_checked = true;
            aether_write("AETHER USER WINDOW INVALID RESIZE REJECTED\n",
                         sizeof("AETHER USER WINDOW INVALID RESIZE REJECTED\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'x' &&
            invalid_resize_checked && !resize_request_done) {
            if (!aether_window_client_resize(&client, window, 90, 90,
                                             &reply)) return 9;
            resize_request_done = true;
            aether_write("AETHER USER WINDOW RESIZE REQUEST OK\n",
                         sizeof("AETHER USER WINDOW RESIZE REQUEST OK\n") - 1u);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'t') {
            struct aether_window_request request = {
                .operation = AETHER_WINDOW_SET_DESKTOP_CONFIG,
                .version = AETHER_WINDOW_PROTOCOL_VERSION,
                .window = window, .color = 1, .width = 1,
            };
            if (!aether_window_client_request(&client, &request, &reply) ||
                reply.status != -(int64_t)AETHER_EACCES) return 10;
            aether_write("AETHER DESKTOP THEME DENIED\n", sizeof("AETHER DESKTOP THEME DENIED\n") - 1);
        }
        if (event.type == AETHER_WINDOW_EVENT_KEY && event.code == (uint32_t)'q' &&
            resize_request_done) {
            key_received = true;
            aether_write("AETHER USER WINDOW CLIENT EXIT KEY RECEIVED\n",
                         sizeof("AETHER USER WINDOW CLIENT EXIT KEY RECEIVED\n") - 1u);
        }
    }
    return 0;
}
