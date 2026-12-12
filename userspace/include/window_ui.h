#ifndef AETHER_USERSPACE_WINDOW_UI_H
#define AETHER_USERSPACE_WINDOW_UI_H

#include "window_client.h"

static inline void aether_window_ui_glyph(char character, uint8_t rows[5]) {
    if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
    switch (character) {
    case 'A': { const uint8_t value[5] = {2, 5, 7, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'B': { const uint8_t value[5] = {6, 5, 6, 5, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'C': { const uint8_t value[5] = {3, 4, 4, 4, 3};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'D': { const uint8_t value[5] = {6, 5, 5, 5, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'E': { const uint8_t value[5] = {7, 4, 6, 4, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'F': { const uint8_t value[5] = {7, 4, 6, 4, 4};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'G': { const uint8_t value[5] = {3, 4, 5, 5, 3};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'H': { const uint8_t value[5] = {5, 5, 7, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'I': { const uint8_t value[5] = {7, 2, 2, 2, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'J': { const uint8_t value[5] = {1, 1, 1, 5, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'K': { const uint8_t value[5] = {5, 5, 6, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'L': { const uint8_t value[5] = {4, 4, 4, 4, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'M': { const uint8_t value[5] = {5, 7, 7, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'N': { const uint8_t value[5] = {5, 7, 7, 7, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'O': { const uint8_t value[5] = {2, 5, 5, 5, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'P': { const uint8_t value[5] = {6, 5, 6, 4, 4};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'Q': { const uint8_t value[5] = {2, 5, 5, 3, 1};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'R': { const uint8_t value[5] = {6, 5, 6, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'S': { const uint8_t value[5] = {3, 4, 2, 1, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'T': { const uint8_t value[5] = {7, 2, 2, 2, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'U': { const uint8_t value[5] = {5, 5, 5, 5, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'V': { const uint8_t value[5] = {5, 5, 5, 5, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'W': { const uint8_t value[5] = {5, 5, 7, 7, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'X': { const uint8_t value[5] = {5, 5, 2, 5, 5};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'Y': { const uint8_t value[5] = {5, 5, 2, 2, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case 'Z': { const uint8_t value[5] = {7, 1, 2, 4, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '0': { const uint8_t value[5] = {7, 5, 5, 5, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '1': { const uint8_t value[5] = {2, 6, 2, 2, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '2': { const uint8_t value[5] = {6, 1, 2, 4, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '3': { const uint8_t value[5] = {6, 1, 2, 1, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '4': { const uint8_t value[5] = {5, 5, 7, 1, 1};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '5': { const uint8_t value[5] = {7, 4, 6, 1, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '6': { const uint8_t value[5] = {3, 4, 7, 5, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '7': { const uint8_t value[5] = {7, 1, 2, 2, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '8': { const uint8_t value[5] = {7, 5, 7, 5, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '9': { const uint8_t value[5] = {7, 5, 7, 1, 6};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '.': { const uint8_t value[5] = {0, 0, 0, 0, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '-': { const uint8_t value[5] = {0, 0, 7, 0, 0};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '_': { const uint8_t value[5] = {0, 0, 0, 0, 7};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case ':': { const uint8_t value[5] = {0, 2, 0, 2, 0};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '/': { const uint8_t value[5] = {1, 1, 2, 4, 4};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    case '?': { const uint8_t value[5] = {6, 1, 2, 0, 2};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    default: { const uint8_t value[5] = {0, 0, 0, 0, 0};
        for (uint32_t i = 0; i < 5; ++i) rows[i] = value[i];
        break;
    }
    }
}

static inline bool aether_window_ui_text(
    struct aether_window_client *client, uint32_t window, int32_t x, int32_t y,
    const char *text, uint32_t color, uint32_t scale,
    struct aether_window_reply *reply) {
    if (text == 0 || scale == 0 || scale > 4) return false;
    for (; *text != '\0'; ++text, x += (int32_t)(4u * scale)) {
        uint8_t rows[5];
        aether_window_ui_glyph(*text, rows);
        for (uint32_t row = 0; row < 5; ++row) {
            uint32_t column = 0;
            while (column < 3) {
                if ((rows[row] & (1u << (2u - column))) == 0) {
                    ++column;
                    continue;
                }
                uint32_t first = column;
                do {
                    ++column;
                } while (column < 3 &&
                    (rows[row] & (1u << (2u - column))) != 0);
                if (!aether_window_client_fill(client, window,
                    x + (int32_t)(first * scale),
                    y + (int32_t)(row * scale),
                    (column - first) * scale, scale, color, reply)) return false;
            }
        }
    }
    return true;
}

#endif
