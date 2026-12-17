#include "include/aether.h"
#include "crypto_vectors.h"
uint64_t aether_main(void) {
    if (crypto_vectors()) {
        aether_write("AETHER USER TEST FAILED\n",sizeof("AETHER USER TEST FAILED\n")-1);
        return 1;
    }
    aether_write("AETHER CRYPTO VECTORS OK\n",sizeof("AETHER CRYPTO VECTORS OK\n")-1);
    return UINT64_C(0x4145582d52554e31);
}
