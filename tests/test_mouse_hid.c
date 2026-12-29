#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../kernel/mouse.h"

int main(void) {
    struct aether_mouse_event event = {0};
    const uint8_t move_and_click[] = {1u, 12u, 249u};
    assert(aether_mouse_handle_hid_report(7u, move_and_click,
                                          sizeof(move_and_click)));
    assert(aether_mouse_try_read_event(7u, &event));
    assert(event.delta_x == 12 && event.delta_y == 7 && event.buttons == 1u);
    assert(event.wheel_delta == 0 && event.reserved[0] == 0 && event.reserved[1] == 0);
    assert(!aether_mouse_try_read_event(8u, &event));

    const uint8_t stationary[] = {1u, 0u, 0u};
    assert(!aether_mouse_handle_hid_report(7u, stationary, sizeof(stationary)));
    const uint8_t release[] = {0u, 0u, 0u};
    assert(aether_mouse_handle_hid_report(7u, release, sizeof(release)));
    assert(aether_mouse_try_read_event(7u, &event));
    assert(event.delta_x == 0 && event.delta_y == 0 && event.buttons == 0u);
    assert(event.wheel_delta == 0);
    assert(!aether_mouse_handle_hid_report(7u, release, 2u));

    const uint8_t wheel_up[] = {0x09u, 4u, 0xfcu, 0x3fu};
    assert(aether_mouse_handle_ps2_packet(9u, wheel_up, sizeof(wheel_up)));
    assert(aether_mouse_try_read_event(9u, &event));
    assert(event.delta_x == 4 && event.delta_y == 4 && event.buttons == 0x19u &&
           event.wheel_delta == 1);
    const uint8_t wheel_down[] = {0x08u, 0u, 0u, 0x01u};
    assert(aether_mouse_handle_ps2_packet(9u, wheel_down, sizeof(wheel_down)));
    assert(aether_mouse_try_read_event(9u, &event));
    assert(event.wheel_delta == -1 && event.buttons == 0u);
    const uint8_t plain_ps2[] = {0x18u, 0xffu, 1u};
    assert(aether_mouse_handle_ps2_packet(9u, plain_ps2, sizeof(plain_ps2)));
    assert(aether_mouse_try_read_event(9u, &event));
    assert(event.delta_x == -1 && event.delta_y == -1 && event.wheel_delta == 0);
    const uint8_t bad_sync[] = {0x00u, 0u, 0u, 0u};
    assert(!aether_mouse_handle_ps2_packet(9u, bad_sync, sizeof(bad_sync)));
    const uint8_t ps2_overflow[] = {0xc8u, 0u, 0u, 0u};
    assert(!aether_mouse_handle_ps2_packet(9u, ps2_overflow, sizeof(ps2_overflow)));

    for (uint32_t i = 0; i < 63u; ++i) {
        uint8_t report[] = {0u, (uint8_t)(i % 100u + 1u), 0u};
        assert(aether_mouse_handle_hid_report(7u, report, sizeof(report)));
    }
    const uint8_t overflow[] = {0u, 1u, 0u};
    assert(!aether_mouse_handle_hid_report(7u, overflow, sizeof(overflow)));
    uint32_t drained = 0;
    while (aether_mouse_try_read_event(7u, &event)) ++drained;
    assert(drained == 63u);
    puts("PS/2 wheel/buttons, HID mouse, ownership and bounded queue passed");
    return 0;
}
