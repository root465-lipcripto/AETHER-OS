#include "boot_state.h"
#include "../userspace/sha256.h"

static const uint8_t magic[8] = {'A','E','T','H','B','S','T','1'};
static uint64_t get64(const uint8_t *p) {
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value |= (uint64_t)p[i] << (8u * i);
    return value;
}
static void put64(uint8_t *p, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) p[i] = (uint8_t)(value >> (8u * i));
}
static bool valid(const struct aether_boot_state *s) {
    if (!s || !s->generation || !s->confirmed_sequence || s->confirmed_slot > 1) return false;
    if (s->trial_slot == AETHER_BOOT_NO_TRIAL) return !s->trial_sequence && !s->attempts;
    return s->trial_slot <= 1 && s->trial_slot != s->confirmed_slot &&
           s->trial_sequence > s->confirmed_sequence && s->attempts <= AETHER_BOOT_TRIAL_ATTEMPTS;
}
bool aether_boot_state_encode(const struct aether_boot_state *s, uint8_t out[AETHER_BOOT_STATE_SIZE]) {
    if (!out || !valid(s)) return false;
    for (unsigned i = 0; i < AETHER_BOOT_STATE_SIZE; ++i) out[i] = 0;
    for (unsigned i = 0; i < sizeof(magic); ++i) out[i] = magic[i];
    put64(out + 8, s->generation);
    put64(out + 16, s->confirmed_sequence);
    put64(out + 24, s->trial_sequence);
    out[32] = s->confirmed_slot; out[33] = s->trial_slot; out[34] = s->attempts;
    return aether_sha256_hash(out, 40, out + 40);
}
bool aether_boot_state_decode(const uint8_t in[AETHER_BOOT_STATE_SIZE], struct aether_boot_state *s) {
    uint8_t hash[32];
    if (!in || !s || !aether_crypto_equal(in, magic, sizeof(magic))) return false;
    for (unsigned i = 35; i < 40; ++i) if (in[i]) return false;
    if (!aether_sha256_hash(in, 40, hash) || !aether_crypto_equal(hash, in + 40, sizeof(hash))) return false;
    struct aether_boot_state decoded = {get64(in + 8), get64(in + 16), get64(in + 24),
                                       in[32], in[33], in[34]};
    if (!valid(&decoded)) return false;
    *s = decoded;
    return true;
}
int aether_boot_state_select(const uint8_t a[AETHER_BOOT_STATE_SIZE],
                             const uint8_t b[AETHER_BOOT_STATE_SIZE], struct aether_boot_state *s) {
    struct aether_boot_state x, y;
    bool vx = aether_boot_state_decode(a, &x), vy = aether_boot_state_decode(b, &y);
    if (!s || (!vx && !vy)) return -1;
    if (vx && vy && x.generation == y.generation &&
        !aether_crypto_equal(a, b, AETHER_BOOT_STATE_SIZE)) return -1;
    if (vx && (!vy || x.generation >= y.generation)) { *s = x; return 0; }
    *s = y; return 1;
}
static bool advance(struct aether_boot_state *s) {
    if (!valid(s) || s->generation == UINT64_MAX) return false;
    ++s->generation;
    return true;
}
bool aether_boot_state_stage(struct aether_boot_state *s, uint8_t slot, uint64_t sequence) {
    if (!valid(s) || s->trial_slot != AETHER_BOOT_NO_TRIAL || slot > 1 ||
        slot == s->confirmed_slot || sequence <= s->confirmed_sequence ||
        !advance(s)) return false;
    s->trial_slot = slot; s->trial_sequence = sequence; s->attempts = AETHER_BOOT_TRIAL_ATTEMPTS;
    return true;
}
bool aether_boot_state_attempt(struct aether_boot_state *s) {
    if (!valid(s) || s->trial_slot == AETHER_BOOT_NO_TRIAL || !s->attempts || !advance(s)) return false;
    --s->attempts;
    return true;
}
bool aether_boot_state_abandon(struct aether_boot_state *s) {
    if (!valid(s) || s->trial_slot == AETHER_BOOT_NO_TRIAL || !advance(s)) return false;
    s->trial_slot = AETHER_BOOT_NO_TRIAL; s->trial_sequence = 0; s->attempts = 0;
    return true;
}
bool aether_boot_state_confirm(struct aether_boot_state *s, uint64_t sequence) {
    if (!valid(s) || s->trial_slot == AETHER_BOOT_NO_TRIAL ||
        s->attempts == AETHER_BOOT_TRIAL_ATTEMPTS || sequence != s->trial_sequence || !advance(s)) return false;
    s->confirmed_slot = s->trial_slot; s->confirmed_sequence = s->trial_sequence;
    s->trial_slot = AETHER_BOOT_NO_TRIAL; s->trial_sequence = 0; s->attempts = 0;
    return true;
}
