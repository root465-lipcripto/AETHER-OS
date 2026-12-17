#include "include/aether.h"
#include "include/window_client.h"

int64_t aether_main(void) {
    struct aether_window_client client = {0};
    struct aether_window_reply reply;
    uint32_t window;
    if (!aether_window_client_connect(&client) ||
        !aether_window_client_open(&client, 80, 40, 480, 300, &window, &reply) ||
        !aether_window_client_fill(&client, window, 0, 0, 480, 300,
                                   UINT32_C(0xff345678), &reply)) {
        aether_write("AETHER BENCH FAILED\n", sizeof("AETHER BENCH FAILED\n") - 1);
        return 1;
    }
    aether_write("AETHER BENCH BACKDROP READY\n", sizeof("AETHER BENCH BACKDROP READY\n") - 1);
    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client, &event)) return 2;
    }
}
