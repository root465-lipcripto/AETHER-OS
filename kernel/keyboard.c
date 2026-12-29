#include "keyboard.h"
#include "../userspace/include/input_keys.h"

#define KBD_DATA 0x60u
#define KBD_STATUS 0x64u
#define KBD_COMMAND 0x64u
#define KBD_BUFFER_SIZE 128u

struct keyboard_event {
    uint64_t owner;
    uint8_t value;
};

static volatile struct keyboard_event buffer[KBD_BUFFER_SIZE];
static volatile uint16_t read_at, write_at;
static volatile uint64_t key_count;
static bool shift, shift_left, shift_right, caps_lock, extended;
static bool control_left, control_right;
static uint8_t function_keys_down;
static uint8_t hid_previous[6];
static bool hid_caps_lock;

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

static bool command(uint8_t value) {
    if (!wait_input_empty()) return false;
    outb(KBD_DATA, value);
    if (!wait_output_full()) return false;
    return inb(KBD_DATA) == 0xfau;
}

bool aether_keyboard_init(void) {
    if (inb(KBD_STATUS) == 0xffu) return false;
    if (!wait_input_empty()) return false;
    outb(KBD_COMMAND, 0xadu); /* Disable port 1 while configuring it. */
    for (uint32_t i = 0; i < 32u && (inb(KBD_STATUS) & 1u); ++i)
        (void)inb(KBD_DATA);
    if (!wait_input_empty()) return false;
    outb(KBD_COMMAND, 0x20u);
    if (!wait_output_full()) return false;
    uint8_t config = inb(KBD_DATA);
    if (config == 0xffu) return false;
    config = (uint8_t)((config | 1u | 0x40u) & (uint8_t)~0x10u);
    if (!wait_input_empty()) return false;
    outb(KBD_COMMAND, 0x60u);
    if (!wait_input_empty()) return false;
    outb(KBD_DATA, config);
    if (!wait_input_empty()) return false;
    outb(KBD_COMMAND, 0xaeu);
    if (!command(0xf5u) || !command(0xf4u)) return false;
    return true;
}

static uint8_t translate(uint8_t code) {
    static const char plain[128] = {
        [0x01]=27,
        [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',[0x07]='6',
        [0x08]='7',[0x09]='8',[0x0a]='9',[0x0b]='0',[0x0c]='-',[0x0d]='=',
        [0x0e]=8,[0x0f]='\t',[0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',
        [0x14]='t',[0x15]='y',[0x16]='u',[0x17]='i',[0x18]='o',[0x19]='p',
        [0x1a]='[',[0x1b]=']',[0x1c]='\n',[0x1e]='a',[0x1f]='s',[0x20]='d',
        [0x21]='f',[0x22]='g',[0x23]='h',[0x24]='j',[0x25]='k',[0x26]='l',
        [0x27]=';',[0x28]='\'',[0x29]='`',[0x2b]='\\',[0x2c]='z',[0x2d]='x',
        [0x2e]='c',[0x2f]='v',[0x30]='b',[0x31]='n',[0x32]='m',[0x33]=',',
        [0x34]='.',[0x35]='/',[0x37]='*',[0x39]=' ',
    };
    static const char shifted[128] = {
        [0x01]=27,
        [0x02]='!',[0x03]='@',[0x04]='#',[0x05]='$',[0x06]='%',[0x07]='^',
        [0x08]='&',[0x09]='*',[0x0a]='(',[0x0b]=')',[0x0c]='_',[0x0d]='+',
        [0x0e]=8,[0x0f]='\t',[0x10]='Q',[0x11]='W',[0x12]='E',[0x13]='R',
        [0x14]='T',[0x15]='Y',[0x16]='U',[0x17]='I',[0x18]='O',[0x19]='P',
        [0x1a]='{',[0x1b]='}',[0x1c]='\n',[0x1e]='A',[0x1f]='S',[0x20]='D',
        [0x21]='F',[0x22]='G',[0x23]='H',[0x24]='J',[0x25]='K',[0x26]='L',
        [0x27]=':',[0x28]='"',[0x29]='~',[0x2b]='|',[0x2c]='Z',[0x2d]='X',
        [0x2e]='C',[0x2f]='V',[0x30]='B',[0x31]='N',[0x32]='M',[0x33]='<',
        [0x34]='>',[0x35]='?',[0x37]='*',[0x39]=' ',
    };
    bool letter = (code >= 0x10u && code <= 0x19u) ||
                  (code >= 0x1eu && code <= 0x26u) ||
                  (code >= 0x2cu && code <= 0x32u);
    bool use_shift = letter ? (shift ^ caps_lock) : shift;
    char c = use_shift ? shifted[code] : plain[code];
    return c > 0 ? (uint8_t)c : 0u;
}

static uint8_t hid_to_set1(uint8_t usage) {
    static const uint8_t map[0x3a] = {
        [0x04]=0x1e,[0x05]=0x30,[0x06]=0x2e,[0x07]=0x20,[0x08]=0x12,
        [0x09]=0x21,[0x0a]=0x22,[0x0b]=0x23,[0x0c]=0x17,[0x0d]=0x24,
        [0x0e]=0x25,[0x0f]=0x26,[0x10]=0x32,[0x11]=0x31,[0x12]=0x18,
        [0x13]=0x19,[0x14]=0x10,[0x15]=0x13,[0x16]=0x1f,[0x17]=0x14,
        [0x18]=0x16,[0x19]=0x2f,[0x1a]=0x11,[0x1b]=0x2d,[0x1c]=0x15,
        [0x1d]=0x2c,[0x1e]=0x02,[0x1f]=0x03,[0x20]=0x04,[0x21]=0x05,
        [0x22]=0x06,[0x23]=0x07,[0x24]=0x08,[0x25]=0x09,[0x26]=0x0a,
        [0x27]=0x0b,[0x28]=0x1c,[0x29]=0x01,[0x2a]=0x0e,[0x2b]=0x0f,
        [0x2c]=0x39,[0x2d]=0x0c,[0x2e]=0x0d,[0x2f]=0x1a,[0x30]=0x1b,
        [0x31]=0x2b,[0x33]=0x27,[0x34]=0x28,[0x35]=0x29,[0x36]=0x33,
        [0x37]=0x34,[0x38]=0x35,
    };
    return usage < sizeof(map) ? map[usage] : 0;
}

static bool hid_was_down(uint8_t usage) {
    for (uint8_t i = 0; i < 6u; ++i)
        if (hid_previous[i] == usage) return true;
    return false;
}

static bool hid_enqueue_byte(uint64_t owner, uint8_t value) {
    if (!value) return false;
    uint16_t next = (uint16_t)((write_at + 1u) % KBD_BUFFER_SIZE);
    if (next == read_at) return false;
    buffer[write_at].owner = owner;
    buffer[write_at].value = value;
    write_at = next;
    ++key_count;
    return true;
}

bool aether_keyboard_handle_hid_report(uint64_t input_owner,
                                       const uint8_t *report, uint16_t length) {
    if (!report || length < 8u) return false;
    for (uint8_t i = 2u; i < 8u; ++i)
        if (report[i] >= 1u && report[i] <= 3u) return false;
    bool received = false;
    uint8_t modifiers = report[0];
    bool use_control = (modifiers & 0x11u) != 0;
    bool saved_shift = shift, saved_caps = caps_lock;
    bool saved_control_left = control_left, saved_control_right = control_right;
    shift = (modifiers & 0x22u) != 0;
    caps_lock = hid_caps_lock;
    control_left = use_control;
    control_right = false;
    for (uint8_t i = 2u; i < 8u; ++i) {
        uint8_t usage = report[i];
        if (usage == 0 || hid_was_down(usage)) continue;
        if (usage == 0x39u) {
            hid_caps_lock = !hid_caps_lock;
            caps_lock = hid_caps_lock;
            continue;
        }
        uint8_t value = 0;
        if (usage >= 0x3au && usage <= 0x3fu)
            value = (uint8_t)(AETHER_KEY_F1 + usage - 0x3au);
        else if (usage == 0x4fu) value = AETHER_KEY_RIGHT;
        else if (usage == 0x50u) value = AETHER_KEY_LEFT;
        else if (usage == 0x51u) value = AETHER_KEY_DOWN;
        else if (usage == 0x52u) value = AETHER_KEY_UP;
        else if (usage == 0x4au) value = AETHER_KEY_HOME;
        else if (usage == 0x4du) value = AETHER_KEY_END;
        else if (usage == 0x4cu) value = AETHER_KEY_DELETE;
        else if (usage == 0x4bu) value = AETHER_KEY_PAGE_UP;
        else if (usage == 0x4eu) value = AETHER_KEY_PAGE_DOWN;
        else {
            uint8_t scan = hid_to_set1(usage);
            if (scan) value = translate(scan);
        }
        if (use_control && value >= 'a' && value <= 'z')
            value = (uint8_t)(value - 'a' + 1u);
        if (!input_owner && value >= AETHER_KEY_F1 && value <= AETHER_KEY_F6)
            continue;
        received |= hid_enqueue_byte(input_owner, value);
    }
    for (uint8_t i = 0; i < 6u; ++i) hid_previous[i] = report[i + 2u];
    shift = saved_shift;
    caps_lock = saved_caps;
    control_left = saved_control_left;
    control_right = saved_control_right;
    return received;
}

bool aether_keyboard_handle_scancode(uint64_t input_owner, uint8_t scan) {
    if (scan == 0xe0u) { extended = true; return false; }
    bool released = (scan & 0x80u) != 0u;
    uint8_t code = (uint8_t)(scan & 0x7fu);
    uint8_t special = 0;
    if (extended) {
        extended = false;
        if (code == 0x1du) { control_right = !released; return false; }
        if (released) return false;
        switch (code) {
        case 0x48: special = AETHER_KEY_UP; break;
        case 0x50: special = AETHER_KEY_DOWN; break;
        case 0x4b: special = AETHER_KEY_LEFT; break;
        case 0x4d: special = AETHER_KEY_RIGHT; break;
        case 0x47: special = AETHER_KEY_HOME; break;
        case 0x4f: special = AETHER_KEY_END; break;
        case 0x53: special = AETHER_KEY_DELETE; break;
        case 0x49: special = AETHER_KEY_PAGE_UP; break;
        case 0x51: special = AETHER_KEY_PAGE_DOWN; break;
        case 0x1c: special = '\n'; break;
        default: return false;
        }
    }
    if (code == 0x1du && !special) { control_left = !released; return false; }
    if (code == 0x2au || code == 0x36u) {
        if (code == 0x2au) shift_left = !released;
        else shift_right = !released;
        shift = shift_left || shift_right;
        return false;
    }
    if (code == 0x3au && !released) { caps_lock = !caps_lock; return false; }
    if (code >= 0x3bu && code <= 0x40u) {
        uint8_t mask = (uint8_t)(1u << (code - 0x3bu));
        if (released) {
            function_keys_down &= (uint8_t)~mask;
            return false;
        }
        if (function_keys_down & mask) return false;
        function_keys_down |= mask;
    }
    if (released) return false;
    uint8_t c;
    if (special) c = special;
    else if (code >= 0x3bu && code <= 0x40u)
        c = (uint8_t)(AETHER_KEY_F1 + code - 0x3bu);
    else
        c = translate(code);
    if ((control_left || control_right) && c >= 'a' && c <= 'z') c = (uint8_t)(c - 'a' + 1);
    /* Function-key codes belong to the graphical input stream. */
    if (!input_owner && c >= AETHER_KEY_F1 && c <= AETHER_KEY_F6) return false;
    if (!c) return false;
    uint16_t next = (uint16_t)((write_at + 1u) % KBD_BUFFER_SIZE);
    if (next == read_at) return false;
    buffer[write_at].owner = input_owner;
    buffer[write_at].value = c;
    write_at = next;
    ++key_count;
    return true;
}

bool aether_keyboard_handle_irq(uint64_t input_owner) {
    bool received = false;
    for (uint32_t drained = 0; drained < 16u && (inb(KBD_STATUS) & 1u); ++drained)
        received |= aether_keyboard_handle_scancode(input_owner, inb(KBD_DATA));
    return received;
}

static uint16_t next_index(uint16_t index) {
    return (uint16_t)((index + 1u) % KBD_BUFFER_SIZE);
}

static void remove_event(uint16_t index) {
    uint16_t next = next_index(index);
    while (next != write_at) {
        buffer[index].owner = buffer[next].owner;
        buffer[index].value = buffer[next].value;
        index = next;
        next = next_index(next);
    }
    write_at = index;
}

bool aether_keyboard_try_read_byte(uint64_t input_owner, uint8_t *value) {
    if (!value) return false;
    uint16_t index = read_at;
    while (index != write_at) {
        if (buffer[index].owner == input_owner) {
            *value = buffer[index].value;
            remove_event(index);
            return true;
        }
        index = next_index(index);
    }
    return false;
}

void aether_keyboard_discard_owner(uint64_t input_owner) {
    uint16_t index = read_at;
    while (index != write_at) {
        if (buffer[index].owner == input_owner) remove_event(index);
        else index = next_index(index);
    }
}

uint64_t aether_keyboard_key_count(void) { return key_count; }
