#include "ipv6_reassembly.h"
#include "net_packet.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

#define ETH 14u
#define IP 40u
#define FRAG 8u

static struct aether_ipv6_reassembly state;
static const uint8_t *output;
static uint8_t atomic_output[256];

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static size_t fragment(uint8_t *frame, uint16_t offset, bool more,
                       const uint8_t *data, size_t length, uint32_t id,
                       bool destination_options) {
    size_t extension_length = destination_options ? 8u : 0u;
    size_t fragment_offset = IP + extension_length;
    size_t data_offset = fragment_offset + FRAG;
    size_t ipv6_payload_length = extension_length + FRAG + length;
    memset(frame, 0, ETH + IP + ipv6_payload_length);
    frame[0] = 2; frame[5] = 1; frame[6] = 2; frame[11] = 2;
    put16(frame + 12, AETHER_ETHERNET_TYPE_IPV6);
    frame[14] = 0x60;
    put16(frame + 18, (uint16_t)ipv6_payload_length);
    frame[20] = destination_options ? 60u : 44u;
    frame[21] = 64;
    frame[22] = 0x20; frame[38] = 0x20; frame[53] = 1;
    if (destination_options) {
        frame[54] = 44;
        frame[55] = 0;
    }
    uint8_t *header = frame + ETH + fragment_offset;
    header[0] = 17;
    put16(header + 2, (uint16_t)(offset | (more ? 1u : 0u)));
    put16(header + 4, (uint16_t)(id >> 16));
    put16(header + 6, (uint16_t)id);
    if (length) memcpy(frame + ETH + data_offset, data, length);
    return ETH + IP + ipv6_payload_length;
}

static enum aether_ipv6_reassembly_result feed(uint8_t *frame, size_t length,
                                                uint64_t now, size_t *out_length) {
    return aether_ipv6_reassembly_feed(&state, frame, length, now, atomic_output,
                                       sizeof(atomic_output), &output,
                                       out_length);
}

int main(void) {
    uint8_t first[128], last[128], overlap[128], second_last[128];
    uint8_t payload[24];
    for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)(i + 1u);
    size_t out_length = 0;

    size_t last_length = fragment(last, 16, false, payload + 16, 8, 0x10203040u, false);
    size_t first_length = fragment(first, 0, true, payload, 16, 0x10203040u, false);
    assert(feed(last, last_length, 100, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(first, first_length, 101, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert(out_length == ETH + IP + sizeof(payload));
    assert(output[20] == 17 && output[18] == 0 && output[19] == sizeof(payload));
    assert(memcmp(output + ETH + IP, payload, sizeof(payload)) == 0);
    struct aether_ethernet_frame ethernet;
    struct aether_ipv6_packet packet;
    assert(aether_ethernet_parse(output, out_length, &ethernet));
    assert(aether_ipv6_parse(&ethernet, &packet) && !packet.fragmented &&
           packet.upper_layer_available && packet.next_header == 17 &&
           packet.payload_length == sizeof(payload));

    memset(&state, 0, sizeof(state));
    last_length = fragment(last, 16, false, payload + 16, 8, 7, true);
    first_length = fragment(first, 0, true, payload, 16, 7, true);
    assert(feed(first, first_length, 200, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(last, last_length, 201, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert(output[20] == 60 && output[ETH + IP] == 17);
    assert(aether_ethernet_parse(output, out_length, &ethernet));
    assert(aether_ipv6_parse(&ethernet, &packet) && !packet.fragmented &&
           packet.extension_count == 1 && packet.next_header == 17 &&
           packet.payload_length == sizeof(payload));

    memset(&state, 0, sizeof(state));
    uint8_t fragmentable[32] = {17, 0};
    memcpy(fragmentable + 8, payload, sizeof(payload));
    last_length = fragment(last, 16, false, fragmentable + 16, 16, 15, false);
    first_length = fragment(first, 0, true, fragmentable, 16, 15, false);
    first[54] = last[54] = 60;
    assert(feed(last, last_length, 220, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(first, first_length, 221, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert(aether_ethernet_parse(output, out_length, &ethernet));
    assert(aether_ipv6_parse(&ethernet, &packet) && packet.extension_count == 1 &&
           packet.next_header == 17 && packet.payload_length == sizeof(payload) &&
           memcmp(packet.payload, payload, sizeof(payload)) == 0);

    memset(&state, 0, sizeof(state));
    first_length = fragment(first, 0, true, payload, 16, 20, false);
    size_t second_first_length = fragment(overlap, 0, true, payload, 16, 21, false);
    last_length = fragment(last, 16, false, payload + 16, 8, 20, false);
    size_t second_last_length = fragment(second_last, 16, false, payload + 16, 8, 21, false);
    assert(feed(first, first_length, 240, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(overlap, second_first_length, 241, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(last, last_length, 242, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert(feed(second_last, second_last_length, 243, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);

    memset(&state, 0, sizeof(state));
    last_length = fragment(last, 16, false, payload + 16, 8, 8, false);
    first_length = fragment(first, 0, true, payload, 16, 8, false);
    first[15] = 0x20;
    last[15] = 0x30;
    assert(feed(first, first_length, 250, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(last, last_length, 251, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert((output[15] & 0x30u) == 0x30u);

    memset(&state, 0, sizeof(state));
    last_length = fragment(last, 16, false, payload + 16, 8, 10, false);
    first_length = fragment(first, 0, true, payload, 16, 10, false);
    last[15] = 0x30;
    assert(feed(first, first_length, 260, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(last, last_length, 261, &out_length) == AETHER_IPV6_REASSEMBLY_DROPPED);

    memset(&state, 0, sizeof(state));
    first_length = fragment(first, 0, true, payload, 16, 9, false);
    size_t overlap_length = fragment(overlap, 8, false, payload + 8, 16, 9, false);
    assert(feed(first, first_length, 300, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(overlap, overlap_length, 301, &out_length) == AETHER_IPV6_REASSEMBLY_DROPPED);
    assert(!state.entries[0].used && !state.entries[1].used);

    memset(&state, 0, sizeof(state));
    first_length = fragment(first, 0, true, payload, 16, 11, false);
    last_length = fragment(last, 16, false, payload + 16, 8, 11, false);
    assert(feed(first, first_length, 400, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    assert(feed(last, last_length, 400 + AETHER_IPV6_REASSEMBLY_TIMEOUT, &out_length) ==
           AETHER_IPV6_REASSEMBLY_PENDING);
    assert(state.entries[0].used && state.entries[0].identification == 11);

    memset(&state, 0, sizeof(state));
    uint8_t small[8] = {0};
    for (unsigned i = 0; i < AETHER_IPV6_REASSEMBLY_MAX_FRAGMENTS; ++i) {
        size_t piece_length = fragment(first, (uint16_t)(i * 8u), true,
                                       small, sizeof(small), 12, false);
        assert(feed(first, piece_length, 450 + i, &out_length) == AETHER_IPV6_REASSEMBLY_PENDING);
    }
    last_length = fragment(last,
        (uint16_t)(AETHER_IPV6_REASSEMBLY_MAX_FRAGMENTS * 8u), false,
        small, sizeof(small), 12, false);
    assert(feed(last, last_length, 520, &out_length) == AETHER_IPV6_REASSEMBLY_DROPPED);

    memset(&state, 0, sizeof(state));
    size_t atomic_length = fragment(first, 0, false, payload, sizeof(payload), 13, false);
    assert(feed(first, atomic_length, 500, &out_length) == AETHER_IPV6_REASSEMBLY_COMPLETE);
    assert(out_length == ETH + IP + sizeof(payload) && output[20] == 17 &&
           memcmp(output + ETH + IP, payload, sizeof(payload)) == 0);

    return 0;
}
