#ifndef AETHER_KERNEL_TLS_H
#define AETHER_KERNEL_TLS_H

#include <stdint.h>

void aether_tls_init_cpu(void);
void aether_tls_set_base(uint64_t base);

#endif
