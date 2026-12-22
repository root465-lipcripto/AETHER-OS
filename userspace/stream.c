#include "include/aether.h"

/* Byte-stream utility used by the shell and by end-to-end tests. */
static bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static bool number(const char *s, uint64_t *value) {
    if (!*s) return false;
    uint64_t n = 0;
    while (*s) {
        if (*s < '0' || *s > '9' || n > (UINT64_MAX - (unsigned)(*s - '0')) / 10u)
            return false;
        n = n * 10u + (unsigned)(*s++ - '0');
    }
    *value = n;
    return true;
}
static bool write_bytes(const uint8_t *bytes, unsigned count) {
    while (count) {
        int64_t n = aether_call2(AETHER_SYS_CONSOLE_WRITE, (uintptr_t)bytes, count);
        if (n <= 0 || (uint64_t)n > count) return false;
        bytes += n; count -= (unsigned)n;
    }
    return true;
}
static void print_count(uint64_t n) {
    uint8_t text[21];
    unsigned at = sizeof(text);
    text[--at] = '\n';
    do { text[--at] = (uint8_t)('0' + n % 10u); n /= 10u; } while (n);
    (void)write_bytes(text + at, sizeof(text) - at);
}
int64_t aether_main(int argc, char **argv) {
    if (argc < 2 || argc > 3) {
        aether_write("stream copy|count|generate N|check N\n", sizeof("stream copy|count|generate N|check N\n") - 1);
        return 1;
    }
    bool generate = equal(argv[1], "generate"), check = equal(argv[1], "check");
    bool copy = equal(argv[1], "copy"), count = equal(argv[1], "count");
    uint64_t expected = 0, total = 0;
    if ((!generate && !check && !copy && !count) ||
        ((generate || check) ? (argc != 3 || !number(argv[2], &expected)) : argc != 2)) return 1;
    uint8_t buffer[256];
    if (generate) {
        while (total < expected) {
            unsigned n = expected - total < sizeof(buffer) ? (unsigned)(expected - total) : sizeof(buffer);
            for (unsigned i = 0; i < n; ++i) buffer[i] = (uint8_t)((total + i) % 251u);
            if (!write_bytes(buffer, n)) return 2;
            total += n;
        }
        return 0;
    }
    for (;;) {
        int64_t n = aether_call2(AETHER_SYS_TASK_STREAM_READ, (uintptr_t)buffer, sizeof(buffer));
        if (n < 0) return 2;
        if (!n) break;
        if (check)
            for (int64_t i = 0; i < n; ++i)
                if (buffer[i] != (uint8_t)((total + (uint64_t)i) % 251u)) return 3;
        if (copy && !write_bytes(buffer, (unsigned)n)) return 2;
        total += (uint64_t)n;
    }
    if (check && total != expected) return 3;
    if (count) print_count(total);
    return 0;
}
