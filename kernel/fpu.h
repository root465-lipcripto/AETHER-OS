#ifndef AETHER_FPU_H
#define AETHER_FPU_H

#include <stdbool.h>
#include <stdint.h>

/* FXSAVE64 format. The baseline covers x87, MMX, MXCSR and XMM0–15. */
struct aether_fpu_state {
    uint8_t bytes[512];
} __attribute__((aligned(16)));

bool aether_fpu_init_cpu(void);
void aether_fpu_state_init(struct aether_fpu_state *state);
void aether_fpu_save(struct aether_fpu_state *state);
void aether_fpu_restore(const struct aether_fpu_state *state);
void aether_fpu_restore_default(void);

#endif
