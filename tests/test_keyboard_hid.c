#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../kernel/keyboard.h"
#include "../userspace/include/input_keys.h"

static void release_all(uint8_t report[8]) {
    for (uint8_t i = 0; i < 8u; ++i) report[i] = 0;
    (void)aether_keyboard_handle_hid_report(0, report, 8);
}

static uint8_t read_key(void) {
    uint8_t key = 0;
    assert(aether_keyboard_try_read_byte(0, &key));
    return key;
}

int main(void) {
    uint8_t report[8] = {0};
    report[2] = 0x04u; /* HID usage A. */
    assert(aether_keyboard_handle_hid_report(0, report, sizeof(report)));
    assert(read_key() == 'a');
    assert(!aether_keyboard_handle_hid_report(0, report, sizeof(report)));

    release_all(report);
    report[0] = 0x02u; /* Left Shift. */
    report[2] = 0x04u;
    assert(aether_keyboard_handle_hid_report(0, report, sizeof(report)));
    assert(read_key() == 'A');

    release_all(report);
    report[0] = 0x01u; /* Left Control + A. */
    report[2] = 0x04u;
    assert(aether_keyboard_handle_hid_report(0, report, sizeof(report)));
    assert(read_key() == 1u);

    release_all(report);
    report[2] = 0x52u; /* Up Arrow. */
    assert(aether_keyboard_handle_hid_report(0, report, sizeof(report)));
    assert(read_key() == AETHER_KEY_UP);

    release_all(report);
    report[2] = 0x01u; /* HID ErrorRollOver must not enqueue input. */
    assert(!aether_keyboard_handle_hid_report(0, report, sizeof(report)));
    assert(!aether_keyboard_try_read_byte(0, &report[0]));

    puts("HID boot keyboard translation, modifiers, de-duplication and rollover passed");
    return 0;
}
