#include "mouse.h"

#define KBD_DATA 0x60u
#define KBD_STATUS 0x64u
#define KBD_COMMAND 0x64u
#define MOUSE_EVENT_CAPACITY 64u

struct queued_mouse_event {
    uint64_t owner;
    struct aether_mouse_event event;
};

static volatile struct queued_mouse_event events[MOUSE_EVENT_CAPACITY];
static volatile uint16_t event_read, event_write;
static uint8_t packet[4];
static uint8_t packet_length;
static uint8_t packet_size = 3u;
static uint64_t packet_owner;
static volatile uint64_t packet_count;
static uint8_t hid_buttons;
static bool initialized;

static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static bool wait_input_empty(void) {
    for (uint32_t i = 0; i < 100000u; ++i)
        if ((inb(KBD_STATUS) & 2u) == 0u) return true;
    return false;
}

static bool wait_output_full(void) {
    for (uint32_t i = 0; i < 100000u; ++i)
        if ((inb(KBD_STATUS) & 1u) != 0u) return true;
    return false;
}

static bool controller_command(uint8_t command) {
    if (!wait_input_empty()) return false;
    outb(KBD_COMMAND, command);
    return true;
}

static bool mouse_command(uint8_t command) {
    if (!controller_command(0xd4u) || !wait_input_empty()) return false;
    outb(KBD_DATA, command);
    if (!wait_output_full()) return false;
    uint8_t status = inb(KBD_STATUS);
    uint8_t response = inb(KBD_DATA);
    return (status & 0xe1u) == 0x21u && response == 0xfau;
}

static bool mouse_sample_rate(uint8_t rate) {
    return mouse_command(0xf3u) && mouse_command(rate);
}

static bool mouse_read_id(uint8_t *id) {
    if (!id || !mouse_command(0xf2u) || !wait_output_full()) return false;
    uint8_t status = inb(KBD_STATUS);
    uint8_t response = inb(KBD_DATA);
    if ((status & 0xe1u) != 0x21u) return false;
    *id = response;
    return true;
}

static bool read_controller_config(uint8_t *config) {
    if (!config || !controller_command(0x20u) || !wait_output_full()) return false;
    *config = inb(KBD_DATA);
    return *config != 0xffu;
}

static bool write_controller_config(uint8_t config) {
    return controller_command(0x60u) && wait_input_empty() &&
           (outb(KBD_DATA, config), wait_input_empty());
}

bool aether_mouse_init(void) {
    event_read = 0;
    event_write = 0;
    packet_length = 0;
    packet_size = 3u;
    packet_count = 0;
    initialized = false;
    if (inb(KBD_STATUS) == 0xffu) return false;

    /* Enable the auxiliary port, then enable IRQ12 without changing IRQ1. */
    if (!controller_command(0xa8u)) return false;
    uint8_t config = 0;
    if (!read_controller_config(&config)) return false;
    config = (uint8_t)((config | 0x02u) & (uint8_t)~0x20u);
    if (!write_controller_config(config)) return false;

    if (!mouse_command(0xf5u)) return false;
    /* Negotiate IntelliMouse wheel mode; unknown devices retain 3-byte mode. */
    uint8_t id = 0;
    if (mouse_sample_rate(200u) && mouse_sample_rate(100u) &&
        mouse_sample_rate(80u) && mouse_read_id(&id) && (id == 3u || id == 4u)) {
        packet_size = 4u;
        if (id == 3u && mouse_sample_rate(200u) && mouse_sample_rate(200u) &&
            mouse_sample_rate(80u) && mouse_read_id(&id) && id != 4u)
            packet_size = 4u;
    }
    if (!mouse_command(0xf4u)) return false;
    initialized = true;
    return true;
}

static uint16_t next_index(uint16_t index) {
    return (uint16_t)((index + 1u) % MOUSE_EVENT_CAPACITY);
}

static void remove_event(uint16_t index) {
    uint16_t next = next_index(index);
    while (next != event_write) {
        events[index].owner = events[next].owner;
        events[index].event = events[next].event;
        index = next;
        next = next_index(next);
    }
    event_write = index;
}

bool aether_mouse_handle_ps2_packet(uint64_t owner, const uint8_t *data,
                                    uint8_t length) {
    if (!data || (length != 3u && length != 4u) || (data[0] & 0x08u) == 0u ||
        (data[0] & 0xc0u) != 0u) return false;
    uint16_t next = next_index(event_write);
    if (next == event_read) return false;
    int16_t dx = (int8_t)data[1];
    int16_t dy = -(int16_t)(int8_t)data[2];
    uint8_t buttons = (uint8_t)(data[0] & 0x07u);
    int8_t wheel = 0;
    if (length == 4u) {
        uint8_t nibble = (uint8_t)(data[3] & 0x0fu);
        /* PS/2 encodes wheel-up as -1; AETHER exposes up as positive. */
        wheel = (int8_t)-((nibble & 0x08u) ? (nibble | 0xf0u) : nibble);
        buttons |= (uint8_t)((data[3] & 0x30u) >> 1);
    }
    events[event_write].owner = owner;
    events[event_write].event.delta_x = dx;
    events[event_write].event.delta_y = dy;
    events[event_write].event.buttons = buttons;
    events[event_write].event.wheel_delta = wheel;
    events[event_write].event.reserved[0] = 0;
    events[event_write].event.reserved[1] = 0;
    event_write = next;
    ++packet_count;
    return true;
}

bool aether_mouse_handle_irq(uint64_t input_owner) {
    if (!initialized) return false;
    bool received = false;
    for (uint32_t drained = 0; drained < 16u; ++drained) {
        uint8_t status = inb(KBD_STATUS);
        if ((status & 1u) == 0u) break;
        uint8_t value = inb(KBD_DATA);
        if ((status & 0x20u) == 0u) continue;
        if (packet_length == 0) {
            if ((value & 0x08u) == 0u) continue;
            packet_owner = input_owner;
        }
        packet[packet_length++] = value;
        if (packet_length == packet_size) {
            uint8_t length = packet_length;
            packet_length = 0;
            received = aether_mouse_handle_ps2_packet(packet_owner, packet,
                                                       length) || received;
        }
    }
    return received;
}

bool aether_mouse_handle_hid_report(uint64_t input_owner,
                                    const uint8_t *report, uint16_t length) {
    if (!report || length < 3u) return false;
    uint8_t buttons = (uint8_t)(report[0] & 0x07u);
    int16_t dx = (int8_t)report[1];
    int16_t dy = -(int16_t)(int8_t)report[2];
    if (dx == 0 && dy == 0 && buttons == hid_buttons) return false;
    uint16_t next = next_index(event_write);
    if (next == event_read) return false;
    events[event_write].owner = input_owner;
    events[event_write].event.delta_x = dx;
    events[event_write].event.delta_y = dy;
    events[event_write].event.buttons = buttons;
    events[event_write].event.wheel_delta = 0;
    events[event_write].event.reserved[0] = 0;
    events[event_write].event.reserved[1] = 0;
    event_write = next;
    hid_buttons = buttons;
    ++packet_count;
    return true;
}

bool aether_mouse_try_read_event(uint64_t input_owner,
                                 struct aether_mouse_event *event) {
    if (!event) return false;
    uint16_t index = event_read;
    while (index != event_write) {
        if (events[index].owner == input_owner) {
            event->delta_x = events[index].event.delta_x;
            event->delta_y = events[index].event.delta_y;
            event->buttons = events[index].event.buttons;
            event->wheel_delta = events[index].event.wheel_delta;
            event->reserved[0] = 0;
            event->reserved[1] = 0;
            remove_event(index);
            return true;
        }
        index = next_index(index);
    }
    return false;
}

void aether_mouse_discard_owner(uint64_t input_owner) {
    uint16_t index = event_read;
    while (index != event_write) {
        if (events[index].owner == input_owner) remove_event(index);
        else index = next_index(index);
    }
}

uint64_t aether_mouse_packet_count(void) { return packet_count; }
uint8_t aether_mouse_packet_size(void) { return packet_size; }
