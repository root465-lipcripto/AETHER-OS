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
    assert(event.reserved[0] == 0 && event.reserved[1] == 0 && event.reserved[2] == 0);
    assert(!aether_mouse_try_read_event(8u, &event));

    const uint8_t stationary[] = {1u, 0u, 0u};
    assert(!aether_mouse_handle_hid_report(7u, stationary, sizeof(stationary)));
    const uint8_t release[] = {0u, 0u, 0u};
    assert(aether_mouse_handle_hid_report(7u, release, sizeof(release)));
    assert(aether_mouse_try_read_event(7u, &event));
    assert(event.delta_x == 0 && event.delta_y == 0 && event.buttons == 0u);
    assert(!aether_mouse_handle_hid_report(7u, release, 2u));

    for (uint32_t i = 0; i < 63u; ++i) {
        uint8_t report[] = {0u, (uint8_t)(i % 100u + 1u), 0u};
        assert(aether_mouse_handle_hid_report(7u, report, sizeof(report)));
    }
    const uint8_t overflow[] = {0u, 1u, 0u};
    assert(!aether_mouse_handle_hid_report(7u, overflow, sizeof(overflow)));
    uint32_t drained = 0;
    while (aether_mouse_try_read_event(7u, &event)) ++drained;
    assert(drained == 63u);
    puts("HID mouse motion, button transitions, ownership and bounded queue passed");
    return 0;
}
