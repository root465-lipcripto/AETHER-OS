#include "ipv6_reassembly.h"
#include "net_packet.h"

#define ETH_HEADER 14u
#define IPV6_HEADER 40u

static void copy_bytes(uint8_t *destination, const uint8_t *source, size_t length) {
    volatile uint8_t *out = destination;
    for (size_t i = 0; i < length; ++i) out[i] = source[i];
}

static uint16_t read16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static void write16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static bool same_identity(const struct aether_ipv6_reassembly_entry *entry,
                          const struct aether_ipv6_packet *packet) {
    if (!entry->used || entry->identification != packet->fragment_id) return false;
    for (unsigned i = 0; i < 16u; ++i)
        if (entry->source[i] != packet->source[i] ||
            entry->destination[i] != packet->destination[i]) return false;
    return true;
}

static bool same_unfragmentable(const struct aether_ipv6_reassembly_entry *entry,
                                const uint8_t *frame, size_t prefix_length,
                                const struct aether_ipv6_packet *packet) {
    if (entry->prefix_length != prefix_length ||
        entry->fragment_next_header != packet->fragment_next_header ||
        entry->previous_next_header_offset != packet->fragment_previous_next_header_offset)
        return false;
    /* Link-layer addresses and the per-fragment payload length may change. */
    const uint8_t *saved = entry->frame + ETH_HEADER;
    const uint8_t *incoming = frame + ETH_HEADER;
    for (size_t i = 0; i < prefix_length - ETH_HEADER; ++i) {
        if (i == 4u || i == 5u) continue;
        if (i == 1u) {
            if ((saved[i] & 0xcfu) != (incoming[i] & 0xcfu)) return false;
            continue;
        }
        if (saved[i] != incoming[i]) return false;
    }
    return true;
}

static struct aether_ipv6_reassembly_entry *find_identity(
    struct aether_ipv6_reassembly *state, const struct aether_ipv6_packet *packet) {
    for (unsigned i = 0; i < AETHER_IPV6_REASSEMBLY_SLOTS; ++i)
        if (same_identity(&state->entries[i], packet)) return &state->entries[i];
    return NULL;
}

static void expire_entries(struct aether_ipv6_reassembly *state, uint64_t now) {
    for (unsigned i = 0; i < AETHER_IPV6_REASSEMBLY_SLOTS; ++i) {
        struct aether_ipv6_reassembly_entry *entry = &state->entries[i];
        if (entry->used && now >= entry->updated_at &&
            now - entry->updated_at >= AETHER_IPV6_REASSEMBLY_TIMEOUT)
            entry->used = false;
    }
}

static struct aether_ipv6_reassembly_entry *allocate_entry(
    struct aether_ipv6_reassembly *state) {
    struct aether_ipv6_reassembly_entry *oldest = &state->entries[0];
    for (unsigned i = 0; i < AETHER_IPV6_REASSEMBLY_SLOTS; ++i) {
        struct aether_ipv6_reassembly_entry *entry = &state->entries[i];
        if (!entry->used) return entry;
        if (entry->updated_at < oldest->updated_at) oldest = entry;
    }
    return oldest;
}

static enum aether_ipv6_reassembly_result emit_packet(
    struct aether_ipv6_reassembly_entry *entry, size_t fragment_data_length,
    const uint8_t **output, size_t *output_length) {
    size_t prefix_length = ETH_HEADER + entry->prefix_length;
    size_t extension_length = entry->prefix_length - IPV6_HEADER;
    if (fragment_data_length > 65535u - extension_length ||
        prefix_length > sizeof(entry->frame) ||
        fragment_data_length > sizeof(entry->frame) - prefix_length)
        return AETHER_IPV6_REASSEMBLY_NO_SPACE;
    uint8_t *ip = entry->frame + ETH_HEADER;
    ip[entry->previous_next_header_offset] = entry->fragment_next_header;
    write16(ip + 4, (uint16_t)(extension_length + fragment_data_length));
    *output = entry->frame;
    *output_length = prefix_length + fragment_data_length;
    return AETHER_IPV6_REASSEMBLY_COMPLETE;
}

enum aether_ipv6_reassembly_result aether_ipv6_reassembly_feed(
    struct aether_ipv6_reassembly *state, const uint8_t *frame, size_t frame_length,
    uint64_t now, uint8_t *atomic_output, size_t atomic_output_capacity,
    const uint8_t **output, size_t *output_length) {
    if (!state || !frame || !atomic_output || !output || !output_length)
        return AETHER_IPV6_REASSEMBLY_DROPPED;
    *output = NULL;
    *output_length = 0;
    expire_entries(state, now);
    struct aether_ethernet_frame ethernet;
    struct aether_ipv6_packet packet;
    if (!aether_ethernet_parse(frame, frame_length, &ethernet) ||
        !aether_ipv6_parse(&ethernet, &packet)) return AETHER_IPV6_REASSEMBLY_DROPPED;
    if (!packet.fragmented) return AETHER_IPV6_REASSEMBLY_NOT_FRAGMENT;

    const uint8_t *ip = ethernet.payload;
    size_t fragment_header_offset = packet.fragment_header_offset;
    size_t fragment_payload_offset = packet.fragment_payload_offset;
    size_t prefix_length = fragment_header_offset;
    size_t payload_length = read16(ip + 4);
    if (fragment_header_offset < IPV6_HEADER || fragment_header_offset > AETHER_IPV6_REASSEMBLY_MAX_PREFIX ||
        fragment_payload_offset != fragment_header_offset + 8u ||
        fragment_payload_offset - IPV6_HEADER > payload_length ||
        packet.fragment_previous_next_header_offset >= fragment_header_offset ||
        payload_length > ethernet.payload_length - IPV6_HEADER)
        return AETHER_IPV6_REASSEMBLY_DROPPED;
    size_t data_length = payload_length - (fragment_payload_offset - IPV6_HEADER);
    size_t offset = (size_t)packet.fragment_offset * 8u;
    size_t max_data = 65535u - (fragment_header_offset - IPV6_HEADER);
    if ((!data_length && (packet.more_fragments || packet.fragment_offset != 0)) ||
        (packet.more_fragments && (data_length & 7u)) ||
        offset > max_data || data_length > max_data - offset)
        return AETHER_IPV6_REASSEMBLY_DROPPED;

    if (!packet.more_fragments && packet.fragment_offset == 0) {
        size_t output_size = ETH_HEADER + prefix_length + data_length;
        size_t extension_length = prefix_length - IPV6_HEADER;
        if (data_length > 65535u - extension_length || output_size > atomic_output_capacity)
            return AETHER_IPV6_REASSEMBLY_NO_SPACE;
        copy_bytes(atomic_output, frame, ETH_HEADER + prefix_length);
        atomic_output[ETH_HEADER + packet.fragment_previous_next_header_offset] =
            packet.fragment_next_header;
        write16(atomic_output + ETH_HEADER + 4,
                (uint16_t)(extension_length + data_length));
        copy_bytes(atomic_output + ETH_HEADER + prefix_length,
                   ip + fragment_payload_offset, data_length);
        *output = atomic_output;
        *output_length = output_size;
        return AETHER_IPV6_REASSEMBLY_COMPLETE;
    }

    struct aether_ipv6_reassembly_entry *entry = find_identity(state, &packet);
    if (entry && !same_unfragmentable(entry, frame, prefix_length, &packet)) {
        entry->used = false;
        return AETHER_IPV6_REASSEMBLY_DROPPED;
    }
    if (!entry) {
        entry = allocate_entry(state);
        entry->used = true;
        entry->identification = packet.fragment_id;
        entry->prefix_length = (uint16_t)prefix_length;
        entry->fragment_next_header = packet.fragment_next_header;
        entry->previous_next_header_offset = packet.fragment_previous_next_header_offset;
        entry->range_count = 0;
        entry->ecn_mask = 0;
        entry->have_final = false;
        entry->final_length = 0;
        for (unsigned i = 0; i < 16u; ++i) {
            entry->source[i] = packet.source[i];
            entry->destination[i] = packet.destination[i];
        }
        copy_bytes(entry->frame, frame, ETH_HEADER + prefix_length);
    }
    entry->updated_at = now;
    entry->ecn_mask |= (uint8_t)(1u << (packet.traffic_class & 3u));

    size_t end = offset + data_length;
    if ((!packet.more_fragments && entry->have_final && entry->final_length != end) ||
        (entry->have_final && (end > entry->final_length ||
                               (packet.more_fragments && end >= entry->final_length)))) {
        entry->used = false;
        return AETHER_IPV6_REASSEMBLY_DROPPED;
    }
    if (!packet.more_fragments) {
        for (unsigned i = 0; i < entry->range_count; ++i) {
            if (entry->ranges[i].end > end) {
                entry->used = false;
                return AETHER_IPV6_REASSEMBLY_DROPPED;
            }
        }
        entry->have_final = true;
        entry->final_length = (uint16_t)end;
    }
    unsigned insert = 0;
    while (insert < entry->range_count && entry->ranges[insert].start < offset) ++insert;
    if ((insert && entry->ranges[insert - 1u].end > offset) ||
        (insert < entry->range_count && end > entry->ranges[insert].start) ||
        entry->range_count == AETHER_IPV6_REASSEMBLY_MAX_FRAGMENTS) {
            entry->used = false;
            return AETHER_IPV6_REASSEMBLY_DROPPED;
    }
    copy_bytes(entry->frame + ETH_HEADER + prefix_length + offset,
               ip + fragment_payload_offset, data_length);
    for (unsigned i = entry->range_count; i > insert; --i)
        entry->ranges[i] = entry->ranges[i - 1u];
    entry->ranges[insert] = (struct aether_ipv6_reassembly_range){
        .start = (uint16_t)offset, .end = (uint16_t)end};
    ++entry->range_count;
    if (!entry->have_final) return AETHER_IPV6_REASSEMBLY_PENDING;
    size_t covered = 0;
    for (unsigned i = 0; i < entry->range_count; ++i) {
        if (entry->ranges[i].start != covered) return AETHER_IPV6_REASSEMBLY_PENDING;
        covered = entry->ranges[i].end;
    }
    if (covered != entry->final_length) return AETHER_IPV6_REASSEMBLY_PENDING;

    bool not_ect = (entry->ecn_mask & 1u) != 0;
    bool ect = (entry->ecn_mask & 6u) != 0;
    bool ce = (entry->ecn_mask & 8u) != 0;
    if ((not_ect && (ect || ce)) || (!ce && entry->ecn_mask != 1u &&
                                     entry->ecn_mask != 2u && entry->ecn_mask != 4u)) {
        entry->used = false;
        return AETHER_IPV6_REASSEMBLY_DROPPED;
    }
    uint8_t result_ecn = ce ? 3u : entry->ecn_mask == 4u ? 2u : entry->ecn_mask == 2u ? 1u : 0u;
    entry->frame[ETH_HEADER + 1u] =
        (uint8_t)((entry->frame[ETH_HEADER + 1u] & 0xcfu) | (result_ecn << 4));

    enum aether_ipv6_reassembly_result result = emit_packet(entry, entry->final_length,
                                                            output, output_length);
    entry->used = false;
    return result;
}
