#include "include/aether.h"
#include "include/window_client.h"

static void mark(const char *text) {
    size_t n = 0;
    while (text[n]) ++n;
    aether_write(text, n);
}

int64_t aether_main(void) {
    struct aether_window_client client = {0};
    struct aether_window_reply reply;
    uint32_t foreground;
    if (!aether_window_client_connect(&client) ||
        !aether_window_client_open(&client, 20, 20, 400, 240, &foreground, &reply) ||
        !aether_window_client_fill(&client, foreground, 0, 0, 400, 240,
                                   UINT32_C(0xb0cc8844), &reply)) goto failed;
    mark("AETHER BENCH BEGIN HORIZONTAL\n");
    for (unsigned i = 0; i < 12; ++i)
        if (!aether_window_client_move(&client, foreground, 30 + (int32_t)i * 12, 20, &reply))
            goto failed;
    mark("AETHER BENCH END HORIZONTAL\n");
    mark("AETHER BENCH BEGIN DIAGONAL\n");
    for (unsigned i = 0; i < 12; ++i)
        if (!aether_window_client_move(&client, foreground, 150 - (int32_t)i * 10,
                                       120 - (int32_t)i * 8, &reply)) goto failed;
    mark("AETHER BENCH END DIAGONAL\n");
    mark("AETHER BENCH BEGIN JUMP\n");
    for (unsigned i = 0; i < 12; ++i)
        if (!aether_window_client_move(&client, foreground, i % 2 ? 20 : 220,
                                       i % 2 ? 20 : 120, &reply)) goto failed;
    mark("AETHER BENCH END JUMP\n");
    if (!aether_window_client_close(&client, foreground, &reply)) goto failed;
    mark("AETHER BENCH DONE\n");
    return 0;
failed:
    mark("AETHER BENCH FAILED\n");
    return 1;
}
