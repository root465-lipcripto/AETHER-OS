#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "random.h"

int main(void) {
    uint8_t a[AETHER_RANDOM_MAX], b[AETHER_RANDOM_MAX];
    assert(aether_random_fill(NULL, 0));
    assert(!aether_random_fill(NULL, 1));
    assert(!aether_random_fill(a, AETHER_RANDOM_MAX + 1));
    if (aether_random_available()) {
        assert(aether_random_fill(a, sizeof(a)));
        assert(aether_random_fill(b, sizeof(b)));
        assert(memcmp(a, b, sizeof(a)) != 0);
        puts("Hardware randomness available and sampled");
    } else {
        assert(!aether_random_fill(a, sizeof(a)));
        puts("Hardware randomness unavailable and rejected");
    }
    return 0;
}
