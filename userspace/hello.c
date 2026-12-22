#include "include/aether.h"

/* Small example of a native program with arguments and console output. */
int64_t aether_main(int argc, char **argv) {
    if (argc == 1) {
        aether_write("Hello from AETHER.\n", sizeof("Hello from AETHER.\n") - 1);
        return 0;
    }
    for (int i = 1; i < argc; ++i) {
        size_t length = 0;
        while (argv[i][length]) ++length;
        aether_write(argv[i], length);
        aether_write(i + 1 == argc ? "\n" : " ", 1);
    }
    return 0;
}
