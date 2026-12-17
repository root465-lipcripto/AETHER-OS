#include "random.h"

bool aether_random_available(void) {
    uint32_t a = 0, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (a < 1) return false;
    a = 1;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (c & (UINT32_C(1) << 30)) != 0;
}
static bool random_word(uint64_t *word) {
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        uint64_t value;
        unsigned char ready;
        __asm__ volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(ready) : : "cc");
        if (ready) { *word = value; return true; }
        __asm__ volatile("pause");
    }
    return false;
}
bool aether_random_fill(uint8_t *output, size_t length) {
    if (length > AETHER_RANDOM_MAX || (!output && length)) return false;
    if (!length) return true;
    if (!aether_random_available()) return false;
    for (size_t i = 0; i < length;) {
        uint64_t word;
        if (!random_word(&word)) {
            for (size_t j = 0; j < i; ++j) output[j] = 0;
            return false;
        }
        for (unsigned j = 0; j < 8 && i < length; ++j, ++i) {
            output[i] = (uint8_t)word;
            word >>= 8;
        }
    }
    return true;
}
