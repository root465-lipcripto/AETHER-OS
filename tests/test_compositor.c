#include "compositor.h"
#include <stdio.h>
#include <stdlib.h>

static void require(bool condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "compositor test failed: %s\n", message);
        exit(1);
    }
}

int main(void) {
    {
        const uint32_t source[] = {0xff112233u, 0xff445566u, 0xff778899u, 0xffaabbccu};
        uint32_t out[5 * 5];
        for (unsigned i = 0; i < 25; ++i) out[i] = 0xdeadbeefu;
        if (!aether_compositor_scale(out, 4, 4, 5, source, 2, 2, 2) ||
            out[0] != 0x112233u || out[1] != 0x112233u ||
            out[2] != 0x445566u || out[10] != 0x778899u ||
            out[18] != 0xaabbccu || out[4] != 0xdeadbeefu ||
            aether_compositor_scale(out, 0, 4, 5, source, 2, 2, 2)) return 99;
    }

    require(aether_compositor_selftest() == 0,
            "clipping, alpha blend, and validation self-test");

    uint32_t output[12];
    for (size_t i = 0; i < sizeof(output) / sizeof(output[0]); ++i)
        output[i] = UINT32_C(0xdeadbeef);
    const struct aether_compositor_layer invisible = {
        .pixels = (const uint32_t[]){UINT32_C(0x00010203)},
        .width = 1, .height = 1, .stride = 1, .x = 1, .y = 1,
    };
    require(aether_compositor_render(output, 3, 2, 4, UINT32_C(0xff112233),
                                     &invisible, 1), "valid padded destination accepted");
    require(output[0] == UINT32_C(0x00112233) &&
            output[5] == UINT32_C(0x00112233), "alpha-zero source leaves background intact");
    require(output[3] == UINT32_C(0xdeadbeef) &&
            output[7] == UINT32_C(0xdeadbeef) &&
            output[11] == UINT32_C(0xdeadbeef), "destination stride padding untouched");
    require(!aether_compositor_render(output, 3, 2, 2, 0, 0, 0),
            "destination stride narrower than width rejected");
    require(!aether_compositor_render(output, 3, 2, 4, 0, 0,
                                     AETHER_COMPOSITOR_MAX_LAYERS + 1u),
            "excessive layer count rejected");
    puts("2D compositor surface tests passed");
    return 0;
}
