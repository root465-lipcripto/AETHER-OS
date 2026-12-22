#include "include/aether.h"

/* A small interactive AEX example. The terminal supplies a completed line. */
int64_t aether_main(void) {
    char line[128];
    aether_write("Input: ", sizeof("Input: ") - 1u);
    int64_t count = aether_call2(AETHER_SYS_CONSOLE_READ, (uintptr_t)line, sizeof(line));
    if (count < 0) return 1;
    if (!count) {
        aether_write("End of input.\n", sizeof("End of input.\n") - 1u);
        return 0;
    }
    aether_write("You entered: ", sizeof("You entered: ") - 1u);
    aether_write(line, (size_t)count);
    aether_write("\n", 1);
    return 0;
}
