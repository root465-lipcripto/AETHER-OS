#ifndef AETHER_TRIAL_ACK_H
#define AETHER_TRIAL_ACK_H

#include <stdbool.h>
#include <stdint.h>

#define AETHER_TRIAL_ACK_MAGIC UINT64_C(0x41455448414c5631)
#define AETHER_TRIAL_ACK_NO_SLOT UINT32_C(0xffffffff)

struct aether_trial_ack {
    uint64_t magic;
    uint64_t generation;
    uint64_t sequence;
    uint32_t slot;
    uint32_t checksum;
};

static inline uint32_t aether_trial_ack_checksum(const struct aether_trial_ack *ack) {
    uint64_t folded = ack->magic ^ ack->generation ^ ack->sequence ^
                      ((uint64_t)ack->slot << 32) ^ UINT64_C(0x9e3779b97f4a7c15);
    return (uint32_t)folded ^ (uint32_t)(folded >> 32);
}

static inline bool aether_trial_ack_valid(const struct aether_trial_ack *ack) {
    return ack && ack->magic == AETHER_TRIAL_ACK_MAGIC && ack->generation != 0 &&
           ack->sequence != 0 && ack->slot < 2u &&
           ack->checksum == aether_trial_ack_checksum(ack);
}

static inline void aether_trial_ack_init(struct aether_trial_ack *ack,
                                         uint64_t generation, uint64_t sequence,
                                         uint32_t slot) {
    ack->magic = AETHER_TRIAL_ACK_MAGIC;
    ack->generation = generation;
    ack->sequence = sequence;
    ack->slot = slot;
    ack->checksum = aether_trial_ack_checksum(ack);
}

_Static_assert(sizeof(struct aether_trial_ack) == 32, "trial ack wire size");

#endif
