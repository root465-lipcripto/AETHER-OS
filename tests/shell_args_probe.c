#include "include/aether.h"

static int equal(const char *left, const char *right) {
    while (*left && *left == *right) { ++left; ++right; }
    return *left == *right;
}

static int valid_max_argument(const char *value) {
    unsigned length = 0;
    while (value[length]) {
        if (value[length] != 'x' || length == 63) return 0;
        ++length;
    }
    return length == 63;
}

int64_t aether_main(int argc, char **argv, uint64_t parent) {
    (void)parent;
    int valid = argc >= 1 && argv && argv[argc] == 0;
    if (valid && argc == 5) {
        valid = equal(argv[1], "two words") && equal(argv[2], "escaped value") &&
            equal(argv[3], "") && equal(argv[4], "say \"hi\"");
    } else if (valid && argc == 9) {
        const char *expected[] = {"a", "b", "c", "d", "e", "f", "g", "h"};
        for (unsigned i = 0; valid && i < 8; ++i)
            valid = equal(argv[i + 1u], expected[i]);
    } else if (valid && argc == 2) {
        valid = valid_max_argument(argv[1]);
    } else {
        valid = 0;
    }
    if (!valid) {
        aether_write("AETHER SHELL ARGS FAILED\n",
                     sizeof("AETHER SHELL ARGS FAILED\n") - 1u);
        return 1;
    }
    aether_write("AETHER SHELL ARGS OK\n",
                 sizeof("AETHER SHELL ARGS OK\n") - 1u);
    return 0;
}
