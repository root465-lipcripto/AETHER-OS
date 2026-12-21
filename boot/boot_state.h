#ifndef AETHER_BOOT_STATE_H
#define AETHER_BOOT_STATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_BOOT_STATE_SIZE 72u
#define AETHER_BOOT_NO_TRIAL 255u
#define AETHER_BOOT_TRIAL_ATTEMPTS 3u

struct aether_boot_state {
    uint64_t generation, confirmed_sequence, trial_sequence;
    uint8_t confirmed_slot, trial_slot, attempts;
};

/* Records are encoded explicitly and checksummed. The checksum detects
   corruption and torn writes. It does not authenticate writable disk state. */
bool aether_boot_state_encode(const struct aether_boot_state *, uint8_t out[AETHER_BOOT_STATE_SIZE]);
bool aether_boot_state_decode(const uint8_t in[AETHER_BOOT_STATE_SIZE], struct aether_boot_state *);
int aether_boot_state_select(const uint8_t first[AETHER_BOOT_STATE_SIZE],
                             const uint8_t second[AETHER_BOOT_STATE_SIZE],
                             struct aether_boot_state *);
bool aether_boot_state_stage(struct aether_boot_state *, uint8_t slot, uint64_t sequence);
bool aether_boot_state_attempt(struct aether_boot_state *);
bool aether_boot_state_abandon(struct aether_boot_state *);
bool aether_boot_state_confirm(struct aether_boot_state *, uint64_t sequence);
#endif
