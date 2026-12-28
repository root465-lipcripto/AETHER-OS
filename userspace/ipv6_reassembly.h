#ifndef AETHER_IPV6_REASSEMBLY_H
#define AETHER_IPV6_REASSEMBLY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_IPV6_REASSEMBLY_SLOTS 2u
#define AETHER_IPV6_REASSEMBLY_MAX_DATA 65535u
#define AETHER_IPV6_REASSEMBLY_MAX_PREFIX 2048u
#define AETHER_IPV6_REASSEMBLY_MAX_FRAGMENTS 64u
#define AETHER_IPV6_REASSEMBLY_TIMEOUT 6000u
#define AETHER_IPV6_REASSEMBLY_FRAME_CAPACITY (14u + 40u + 65535u)

enum aether_ipv6_reassembly_result {
    AETHER_IPV6_REASSEMBLY_NOT_FRAGMENT,
    AETHER_IPV6_REASSEMBLY_PENDING,
    AETHER_IPV6_REASSEMBLY_COMPLETE,
    AETHER_IPV6_REASSEMBLY_DROPPED,
    AETHER_IPV6_REASSEMBLY_NO_SPACE
};

struct aether_ipv6_reassembly_range {
    uint16_t start, end;
};

struct aether_ipv6_reassembly_entry {
    uint8_t frame[AETHER_IPV6_REASSEMBLY_FRAME_CAPACITY];
    struct aether_ipv6_reassembly_range ranges[AETHER_IPV6_REASSEMBLY_MAX_FRAGMENTS];
    uint8_t source[16], destination[16];
    uint32_t identification;
    uint64_t updated_at;
    uint16_t prefix_length, final_length, previous_next_header_offset;
    uint8_t fragment_next_header, range_count, ecn_mask;
    bool used, have_final;
};

struct aether_ipv6_reassembly {
    struct aether_ipv6_reassembly_entry entries[AETHER_IPV6_REASSEMBLY_SLOTS];
};

enum aether_ipv6_reassembly_result aether_ipv6_reassembly_feed(
    struct aether_ipv6_reassembly *state, const uint8_t *frame, size_t frame_length,
    uint64_t now, uint8_t *atomic_output, size_t atomic_output_capacity,
    const uint8_t **output, size_t *output_length);

int aether_ipv6_reassembly_test(void);

#endif
