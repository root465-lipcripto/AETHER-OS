#include "include/aether.h"
#include "ipv6_control.h"
#include "ipv6_neighbor.h"
#include "ipv6_router.h"
#include "ipv6_slaac.h"
#include "slaac_iid.h"
#include "ipv6_route.h"
#include "ipv6_reassembly.h"
#include "ipv6_udp.h"
#include "ipv4_udp.h"
#include "ipv4_arp.h"
#include "ipv4_acd.h"
#include "ipv4_neighbor.h"
#include "ipv4_route.h"
#include "ipv4_udp_endpoint.h"
#include "udp_endpoint.h"
#include "dhcp6.h"
#include "dhcp4.h"
#include "tcp_service.h"
#include "include/tcp_protocol.h"
#include "include/neighbor_protocol.h"
#include "include/router_protocol.h"
#include "include/udp_protocol.h"

#define AETHER_NET_SERVICE_WAIT_TICKS (AETHER_CLOCK_HZ / 10u)

static unsigned send_udp(const struct aether_udp_outgoing *datagram, const uint8_t mac[6],
                          const uint8_t peer[6], uint8_t hop_limit, uint8_t *frame, size_t capacity) {
    size_t size = aether_udp_frame(mac, peer, datagram->source, datagram->destination,
        datagram->source_port, datagram->destination_port, hop_limit,
        datagram->payload, datagram->length, frame, capacity);
    return size && aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)frame, size) == (int64_t)size
        ? AETHER_UDP_OK : AETHER_UDP_IO_ERROR;
}

static void put32(uint8_t out[4], uint32_t value) {
    out[0] = (uint8_t)(value >> 24); out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8); out[3] = (uint8_t)value;
}
static uint32_t random_xid(uint32_t fallback) {
    uint32_t value = 0;
    if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)&value, sizeof(value)) != sizeof(value))
        value = fallback + 0x6d2b79f5u;
    return value & 0x00ffffffu;
}

/* DHCP transaction IDs are randomized when the CPU RNG is available. On CPUs
 * without RDRAND, retain a per-service sequence instead of reusing zero. This
 * fallback prevents accidental reuse; it is not an entropy source. */
static uint32_t next_dhcp4_xid(uint32_t *fallback, uint32_t current) {
    uint32_t xid = 0;
    if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)&xid, sizeof(xid)) != sizeof(xid))
        xid = *fallback + 1u;
    if (xid == current) ++xid;
    *fallback = xid;
    return xid;
}

#define IID_SECRET_SIZE 32u
struct stable_iid_context { const uint8_t *secret; const uint8_t *interface_id; };
static bool stable_iid(void *opaque, const uint8_t prefix[8], uint32_t counter,
                       uint8_t iid[AETHER_SLAAC_IID_BYTES]) {
    const struct stable_iid_context *context = opaque;
    return context && aether_slaac_stable_iid(context->secret, IID_SECRET_SIZE,
        prefix, context->interface_id, 6, 0, 0, counter, iid);
}
static bool load_iid_secret(uint8_t secret[IID_SECRET_SIZE]) {
    static const char path[] = "ipv6-iid.key";
    int64_t n = aether_syscall6(AETHER_SYS_AFS_PATH_READ, (uintptr_t)path,
        sizeof(path) - 1u, 0, (uintptr_t)secret, IID_SECRET_SIZE, 0);
    uint8_t nonzero = 0;
    if (n != IID_SECRET_SIZE) return false;
    for (unsigned i = 0; i < IID_SECRET_SIZE; ++i) nonzero |= secret[i];
    return nonzero != 0;
}

static void update_neighbor_timers(struct aether_neighbor_cache *cache,
                                   uint32_t base_ms, uint32_t retransmit_ms,
                                   uint64_t now) {
    uint16_t sample = 0;
    bool random_available = false;
    if (aether_neighbor_reachable_sample_due(cache, base_ms, now))
        random_available = aether_call2(AETHER_SYS_RANDOM, (uintptr_t)&sample,
                                        sizeof(sample)) == sizeof(sample);
    aether_neighbor_update_timers_ms(cache, base_ms, retransmit_ms,
                                     sample, random_available, now);
}

static bool dhcp_configured(const struct aether_dhcp6_client *client) {
    return client->phase == AETHER_DHCP6_BOUND || client->phase == AETHER_DHCP6_INFORMED ||
           client->phase == AETHER_DHCP6_RENEWING || client->phase == AETHER_DHCP6_REBINDING;
}
static bool dhcp_has_lease(const struct aether_dhcp6_client *client) {
    return client->phase == AETHER_DHCP6_BOUND || client->phase == AETHER_DHCP6_RENEWING ||
           client->phase == AETHER_DHCP6_REBINDING;
}
static bool dhcp4_has_lease(const struct aether_dhcp4_client *client) {
    return client->phase == AETHER_DHCP4_BOUND || client->phase == AETHER_DHCP4_RENEWING ||
           client->phase == AETHER_DHCP4_REBINDING;
}
static uint32_t search_generation(const struct aether_router_state *routers,
                                  const struct aether_dhcp6_client *dhcp) {
    return routers->search_generation ^ dhcp->config_generation;
}

static void router_query(const struct aether_router_state *state, const struct aether_slaac *slaac,
                         const struct aether_dhcp6_client *dhcp,
                         const struct aether_dhcp4_client *dhcp4, const uint8_t *query,
                         struct aether_router_result *reply, uint64_t now) {
    *reply = (struct aether_router_result){.operation = AETHER_ROUTER_RESULT,
                                            .status = AETHER_ROUTER_INVALID};
    put32(reply->mtu, state->mtu);
    unsigned index = query[2];
    if (query[1] == AETHER_ROUTER_KIND_DEFAULT && index < AETHER_ROUTER_COUNT) {
        const struct aether_router_entry *r = &state->routers[index];
        reply->status = r->valid ? AETHER_ROUTER_OK : AETHER_ROUTER_EMPTY;
        if (r->valid) {
            reply->flags = (uint8_t)r->preference;
            for (unsigned i = 0; i < 16; ++i) reply->address[i] = r->address[i];
            put32(reply->valid_seconds, aether_router_remaining(r->lifetime, r->since, now));
        }
    } else if (query[1] == AETHER_ROUTER_KIND_ADDRESS && index < AETHER_SLAAC_COUNT) {
        const struct aether_slaac_address *a = &slaac->addresses[index];
        reply->status = a->state == AETHER_SLAAC_EMPTY ? AETHER_ROUTER_EMPTY : AETHER_ROUTER_OK;
        if (reply->status == AETHER_ROUTER_OK) {
            reply->flags = (uint8_t)a->state; reply->prefix_length = 64;
            for (unsigned i = 0; i < 16; ++i) reply->address[i] = a->address[i];
            put32(reply->valid_seconds, aether_slaac_remaining(a->valid_seconds, a->valid_since, now));
            put32(reply->preferred_seconds, aether_slaac_remaining(a->preferred_seconds, a->preferred_since, now));
        }
    } else if (query[1] == AETHER_ROUTER_KIND_SEARCH && index < AETHER_ROUTER_SEARCH_COUNT) {
        unsigned total = state->search_count + (dhcp_configured(dhcp) ? dhcp->config.search_count : 0);
        reply->status = index < total ? AETHER_ROUTER_OK : AETHER_ROUTER_EMPTY;
        if (reply->status == AETHER_ROUTER_OK && index < state->search_count) {
            const struct aether_dnssl_entry *d = &state->search[index];
            reply->prefix_length = d->length;
            put32(reply->address, search_generation(state, dhcp));
            put32(reply->valid_seconds, aether_router_remaining(d->lifetime, d->since, now));
        } else if (reply->status == AETHER_ROUTER_OK) {
            unsigned slot = index - state->search_count;
            reply->prefix_length = dhcp->config.search_length[slot];
            put32(reply->address, search_generation(state, dhcp));
            put32(reply->valid_seconds, UINT32_MAX);
        }
    } else if (query[1] == AETHER_ROUTER_KIND_DNS && index < AETHER_ROUTER_DNS_COUNT) {
        unsigned total = state->dns_count + (dhcp_configured(dhcp) ? dhcp->config.dns_count : 0);
        reply->status = index < total ? AETHER_ROUTER_OK : AETHER_ROUTER_EMPTY;
        if (reply->status == AETHER_ROUTER_OK && index < state->dns_count) {
            const struct aether_rdnss_entry *d = &state->dns[index];
            for (unsigned i = 0; i < 16; ++i) reply->address[i] = d->address[i];
            put32(reply->valid_seconds, aether_router_remaining(d->lifetime, d->since, now));
        } else if (reply->status == AETHER_ROUTER_OK) {
            unsigned slot = index - state->dns_count;
            for (unsigned i = 0; i < 16; ++i) reply->address[i] = dhcp->config.dns[slot][i];
            put32(reply->valid_seconds, UINT32_MAX);
        }
    } else if (query[1] == AETHER_ROUTER_KIND_DNS4 && index < AETHER_ROUTER_DNS4_COUNT) {
        reply->status = dhcp4_has_lease(dhcp4) && index < dhcp4->config.dns_count
            ? AETHER_ROUTER_OK : AETHER_ROUTER_EMPTY;
        if (reply->status == AETHER_ROUTER_OK)
            for (unsigned i = 0; i < 4; ++i) reply->address[i] = dhcp4->config.dns[index][i];
    } else if (query[1] == AETHER_ROUTER_KIND_PREFIX && index < AETHER_PREFIX_COUNT) {
        const struct aether_prefix_entry *p = &state->prefixes[index];
        reply->status = p->on_link || p->autonomous ? AETHER_ROUTER_OK : AETHER_ROUTER_EMPTY;
        if (reply->status == AETHER_ROUTER_OK) {
            reply->flags = (p->on_link ? AETHER_PREFIX_ON_LINK : 0) |
                           (p->autonomous ? AETHER_PREFIX_AUTONOMOUS : 0);
            reply->prefix_length = p->length;
            for (unsigned i = 0; i < 16; ++i) reply->address[i] = p->prefix[i];
            /* Prefer autonomous lifetime for SLAAC when both flags are set. */
            put32(reply->valid_seconds, p->autonomous
                ? aether_router_remaining(p->autonomous_lifetime, p->autonomous_since, now)
                : aether_router_remaining(p->on_link_lifetime, p->on_link_since, now));
            if (p->autonomous)
                put32(reply->preferred_seconds, aether_router_remaining(p->preferred_lifetime, p->autonomous_since, now));
        }
    }
}

int aether_main(void) {
    uint8_t mac[6], address[16];
    uint8_t iid_secret[IID_SECRET_SIZE];
    uint8_t incoming[AETHER_NET_MAX_FRAME], outgoing[AETHER_NET_MAX_FRAME];
    static uint8_t atomic_reassembled[AETHER_NET_MAX_FRAME];
    static struct aether_ipv6_reassembly reassembly;
    if (aether_call1(AETHER_SYS_NET_GET_MAC, (uintptr_t)mac) != 0) {
        aether_write("AETHER IPV6 CONTROL NO NETWORK\n", 31);
        return 1;
    }
    if (!load_iid_secret(iid_secret)) {
        aether_write("AETHER IPV6 IID SECRET UNAVAILABLE\n", 34);
        return 1;
    }
    struct stable_iid_context iid_context = {.secret = iid_secret, .interface_id = mac};
    static const uint8_t link_local_prefix[8] = {0xfe, 0x80};
    bool link_local_ready = false;
    for (uint32_t counter = 0; counter < AETHER_SLAAC_IID_ATTEMPTS; ++counter) {
        uint8_t iid[8];
        if (!stable_iid(&iid_context, link_local_prefix, counter, iid)) return 1;
        address[0] = 0xfe; address[1] = 0x80;
        for (unsigned i = 2; i < 8; ++i) address[i] = 0;
        for (unsigned i = 0; i < 8; ++i) address[8 + i] = iid[i];
        size_t probe_length = aether_ipv6_dad_probe(mac, address, outgoing, sizeof(outgoing));
        if (!probe_length || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing,
                                         probe_length) != (int64_t)probe_length) {
            aether_write("AETHER IPV6 DAD SEND FAILED\n", 28);
            return 1;
        }
        uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        bool duplicate = false;
        while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started < AETHER_CLOCK_HZ) {
            uint64_t length = 0;
            int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)incoming,
                                          sizeof(incoming), (uintptr_t)&length);
            if (result == -AETHER_EAGAIN) {
                /* MSI-X wakes this task immediately; the 100 ms deadline
                   keeps protocol timers moving without a 100 Hz idle poll.
                   The kernel keeps the one-tick fallback without MSI-X. */
                (void)aether_call1(AETHER_SYS_NET_WAIT,
                                   AETHER_NET_SERVICE_WAIT_TICKS);
                continue;
            }
            if (result < 0 || (uint64_t)result != length) return 1;
            if (aether_ipv6_dad_conflict(incoming, (size_t)length, mac, address)) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) { link_local_ready = true; break; }
    }
    if (!link_local_ready) {
        aether_write("AETHER IPV6 DAD DUPLICATE\n", 25);
        return 1;
    }
    aether_write("AETHER IPV6 IID READY\n", 22);
    aether_write("AETHER IPV6 CONTROL READY\n", 26);
    static struct aether_router_state routers = {.mtu = 1500, .reachable_ms = 30000,
                                          .retrans_ms = 1000, .hop_limit = 64};
    struct aether_slaac slaac = {0};
    struct aether_dhcp6_client dhcp = {0};
    struct aether_dhcp4_client dhcp4 = {0};
    struct aether_ipv4_acd ipv4_acd = {0};
    struct aether_ipv4_neighbor_cache ipv4_neighbors = {0};
    uint8_t dhcp_message[512];
    uint8_t dhcp4_message[AETHER_DHCP4_MESSAGE_MAX];
    uint32_t dhcp4_xid = 0;
    if (aether_call2(AETHER_SYS_RANDOM, (uintptr_t)&dhcp4_xid, sizeof(dhcp4_xid)) != sizeof(dhcp4_xid))
        dhcp4_xid = (uint32_t)aether_call0(AETHER_SYS_CLOCK_TICKS) ^ 0xa37e4d91u;
    uint32_t dhcp4_fallback_xid = dhcp4_xid;
    aether_dhcp4_start(&dhcp4, dhcp4_xid,
                       (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS));
    unsigned router_probes = 0;
    uint64_t router_last = 0;
    struct aether_neighbor_cache cache = {0};
    static struct aether_udp_endpoints endpoints;
    static struct aether_ipv4_udp_endpoints endpoints4;
    static struct aether_udp_outgoing udp;
    struct aether_neighbor_request request;
    uint8_t message[64];
    union {
        struct aether_neighbor_result neighbor;
        struct aether_router_result router;
        struct aether_route_result route;
        struct { uint8_t operation, status; } udp;
        uint8_t bytes[64];
    } response = {0};
    size_t response_size = sizeof(response.neighbor);
    uint64_t requester = 0, last_probe = 0;
    unsigned probes = 0;
    uint8_t udp_result_op = AETHER_UDP_SEND_RESULT;
    bool resolving = false, responding = false, udp_pending = false, udp_local = false;
    for (;;) {
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (aether_neighbor_reachable_sample_due(&cache, cache.reachable_base_ms, now))
            update_neighbor_timers(&cache, cache.reachable_base_ms, 0, now);
        aether_router_expire(&routers, now);
        aether_slaac_tick(&slaac, now);
        uint8_t previous_lease[16];
        bool had_lease = dhcp_has_lease(&dhcp);
        if (had_lease) for (unsigned i = 0; i < 16; ++i) previous_lease[i] = dhcp.offer.address[i];
        uint16_t dhcp_random = 0;
        (void)aether_call2(AETHER_SYS_RANDOM, (uintptr_t)&dhcp_random, sizeof(dhcp_random));
        size_t dhcp_length = aether_dhcp6_client_tick(&dhcp, mac, now, dhcp_random,
                                                       dhcp_message, sizeof(dhcp_message));
        if (had_lease && !dhcp_has_lease(&dhcp) &&
            !aether_slaac_dhcp_address(&slaac, previous_lease, 0, 0, now)) return 1;
        if (dhcp_length) {
            static const uint8_t dhcp_multicast[16] = {0xff, 2, [13] = 1, [15] = 2};
            static const uint8_t dhcp_multicast_mac[6] = {0x33, 0x33, 0, 1, 0, 2};
            udp.source_port = 546; udp.destination_port = 547;
            udp.length = dhcp_length;
            for (unsigned i = 0; i < 16; ++i) {
                udp.source[i] = address[i]; udp.destination[i] = dhcp_multicast[i];
            }
            for (size_t i = 0; i < dhcp_length; ++i) udp.payload[i] = dhcp_message[i];
            if (send_udp(&udp, mac, dhcp_multicast_mac, 1, outgoing, sizeof(outgoing)) != AETHER_UDP_OK)
                return 1;
        }
        uint32_t next_xid = next_dhcp4_xid(&dhcp4_fallback_xid, dhcp4.transaction_id);
        size_t dhcp4_length = aether_dhcp4_client_tick(&dhcp4, mac, now,
            next_xid, dhcp4_message, sizeof(dhcp4_message));
        if (dhcp4_length) {
            static const uint8_t broadcast_mac[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
            static const uint8_t broadcast_ipv4[4] = {255, 255, 255, 255};
            const uint8_t *source_ipv4 = (dhcp4.phase == AETHER_DHCP4_RENEWING ||
                                          dhcp4.phase == AETHER_DHCP4_REBINDING)
                ? dhcp4.config.address : (const uint8_t[4]){0};
            const uint8_t *destination_ipv4 = dhcp4.phase == AETHER_DHCP4_RENEWING
                ? dhcp4.config.server : broadcast_ipv4;
            size_t frame_size = aether_ipv4_udp_frame(mac, broadcast_mac,
                source_ipv4, destination_ipv4, 68, 67, 64,
                dhcp4_message, dhcp4_length, outgoing, sizeof(outgoing));
            if (!frame_size || aether_call2(AETHER_SYS_NET_FRAME_SEND,
                    (uintptr_t)outgoing, frame_size) != (int64_t)frame_size) {
                aether_write("AETHER DHCP4 SEND FAILED\n", 25);
                return 1;
            }
        }
        size_t acd_frame = aether_ipv4_acd_tick(&ipv4_acd, mac, now, outgoing, sizeof(outgoing));
        if (acd_frame && aether_call2(AETHER_SYS_NET_FRAME_SEND,
                (uintptr_t)outgoing, acd_frame) != (int64_t)acd_frame) {
            aether_write("AETHER DHCP4 ACD SEND FAILED\n", sizeof("AETHER DHCP4 ACD SEND FAILED\n") - 1);
            return 1;
        }
        if (acd_frame && ipv4_acd.state == AETHER_IPV4_ACD_ACTIVE)
            aether_write("AETHER DHCP4 LEASE ACK\n", 23);
        if (ipv4_acd.state == AETHER_IPV4_ACD_ACTIVE) {
            size_t arp_probe = aether_ipv4_neighbor_poll(&ipv4_neighbors, now, mac,
                ipv4_acd.address, outgoing, sizeof(outgoing));
            if (arp_probe && aether_call2(AETHER_SYS_NET_FRAME_SEND,
                    (uintptr_t)outgoing, arp_probe) != (int64_t)arp_probe) {
                aether_write("AETHER IPV4 ARP SEND FAILED\n", sizeof("AETHER IPV4 ARP SEND FAILED\n") - 1);
                return 1;
            }
        }
        size_t tcp_frame = aether_tcp_service_tick(&routers, &slaac, &cache, mac, address,
                                                    now, outgoing, sizeof(outgoing));
        /* Data and handshake segments are retried by the TCP timer on TX failure. */
        if (tcp_frame) (void)aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, tcp_frame);
        size_t dad = aether_slaac_probe(&slaac, mac, now, outgoing, sizeof(outgoing));
        if (dad && aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, dad) != (int64_t)dad) return 1;
        bool have_router = false;
        for (unsigned i = 0; i < AETHER_ROUTER_COUNT; ++i)
            if (routers.routers[i].valid) have_router = true;
        if (have_router) router_probes = 0;
        else if (router_probes < 3 && (!router_probes || now - router_last >= 400)) {
            size_t size = aether_router_solicit(mac, address, outgoing, sizeof(outgoing));
            if (!size || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, size) != (int64_t)size) {
                aether_write("AETHER IPV6 ROUTER SEND FAILED\n", 31);
                return 1;
            }
            ++router_probes;
            router_last = now;
        }
        size_t probe = aether_neighbor_poll(&cache, now, mac, address, outgoing, sizeof(outgoing));
        if (probe && aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, probe) != (int64_t)probe) {
            aether_write("AETHER IPV6 CONTROL SEND FAILED\n", 32);
            return 1;
        }
        if (!resolving && !responding) {
            int64_t received = aether_call3(AETHER_SYS_IPC_RECEIVE_FROM,
                (uintptr_t)message, sizeof(message), (uintptr_t)&requester);
            if (received >= 0) {
                /* IPC receive may block while DAD and router lifetimes advance. */
                now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
                aether_router_expire(&routers, now);
                aether_slaac_tick(&slaac, now);
                for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i) {
                    uint64_t owner = endpoints4.slots[i].owner;
                    if (owner && aether_call1(AETHER_SYS_IPC_PEER_ALIVE, owner) != 1)
                        (void)aether_ipv4_udp_close(&endpoints4, owner);
                }
                response.neighbor = (struct aether_neighbor_result){.operation = AETHER_NEIGHBOR_RESULT};
                response_size = sizeof(response.neighbor);
                responding = true;
                bool resolve = received == sizeof(request) && message[0] == AETHER_NEIGHBOR_RESOLVE;
                bool confirm = received == sizeof(struct aether_neighbor_confirmation) &&
                               message[0] == AETHER_NEIGHBOR_CONFIRM;
                if (resolve || confirm) {
                    request.operation = message[0];
                    for (unsigned i = 0; i < 16; ++i) request.address[i] = message[i + 1];
                }
                bool ipv4_send = received >= 1 && message[0] == AETHER_IPV4_UDP_SEND;
                bool ipv4_command = received >= 1 && message[0] >= AETHER_IPV4_UDP_BIND &&
                    message[0] <= AETHER_IPV4_UDP_RECV;
                bool ipv4_extended = received > 0 && message[0] >= AETHER_IPV4_UDP_BIND_QUEUED &&
                    message[0] <= AETHER_IPV4_UDP_RELEASE && (message[0] & 1u);
                if (received >= 1 && message[0] == AETHER_IPV4_UDP_BIND) {
                    response.bytes[0] = AETHER_IPV4_UDP_BIND_RESULT;
                    response.bytes[1] = AETHER_UDP_INVALID;
                    if (received == 3 && aether_call1(AETHER_SYS_IPC_PEER_ALIVE, requester) == 1)
                        response.bytes[1] = (uint8_t)aether_ipv4_udp_bind(&endpoints4, requester,
                            (uint16_t)((uint16_t)message[1] << 8 | message[2]));
                    response_size = 2;
                } else if (received == 1 && message[0] == AETHER_IPV4_UDP_CLOSE) {
                    response.bytes[0] = AETHER_IPV4_UDP_CLOSE_RESULT;
                    response.bytes[1] = (uint8_t)aether_ipv4_udp_close(&endpoints4, requester);
                    response_size = 2;
                } else if (received == 1 && message[0] == AETHER_IPV4_UDP_RECV) {
                    bool queued = false;
                    for (unsigned i = 0; i < AETHER_IPV4_UDP_ENDPOINTS; ++i)
                        if (endpoints4.slots[i].owner == requester) queued = endpoints4.slots[i].queued;
                    if (queued) {
                        bool ignored_commit = false;
                        struct aether_ipv4_udp_outgoing ignored_udp;
                        response_size = aether_ipv4_udp_command(&endpoints4, requester, message,
                            (size_t)received, now, response.bytes, &ignored_udp, &ignored_commit);
                    } else {
                        struct aether_ipv4_udp_received packet;
                        response.bytes[0] = AETHER_IPV4_UDP_RECV_RESULT;
                        response.bytes[1] = aether_ipv4_udp_port(&endpoints4, requester)
                            ? AETHER_UDP_EMPTY : AETHER_UDP_INVALID;
                        response_size = 2;
                        if (aether_ipv4_udp_receive(&endpoints4, requester, &packet)) {
                            response.bytes[1] = AETHER_UDP_OK;
                            for (unsigned i = 0; i < 4; ++i) response.bytes[2 + i] = packet.source[i];
                            response.bytes[6] = (uint8_t)(packet.source_port >> 8);
                            response.bytes[7] = (uint8_t)packet.source_port;
                            response.bytes[8] = (uint8_t)(packet.destination_port >> 8);
                            response.bytes[9] = (uint8_t)packet.destination_port;
                            response.bytes[10] = (uint8_t)(packet.length >> 8);
                            response.bytes[11] = (uint8_t)packet.length;
                            for (unsigned i = 0; i < packet.length; ++i)
                                response.bytes[12 + i] = packet.data[i];
                            response_size = 12 + packet.length;
                        }
                    }
                } else if (ipv4_send) {
                    response.bytes[0] = AETHER_IPV4_UDP_SEND_RESULT;
                    response.bytes[1] = AETHER_UDP_INVALID;
                    response_size = 2;
                    uint16_t source_port = aether_ipv4_udp_port(&endpoints4, requester);
                    if (received >= 7 && received <= 7 + AETHER_IPV4_UDP_PAYLOAD_MAX &&
                        source_port && message[5] + message[6] != 0 &&
                        dhcp4_has_lease(&dhcp4) && ipv4_acd.state == AETHER_IPV4_ACD_ACTIVE) {
                        uint8_t source_ip[4], next_hop[4], peer_mac[6];
                        enum aether_ipv4_route_status route = aether_ipv4_route_select(
                            &dhcp4.config, message + 1, source_ip, next_hop);
                        uint16_t destination_port = (uint16_t)((uint16_t)message[5] << 8 | message[6]);
                        size_t payload_length = (size_t)received - 7;
                        if (route == AETHER_IPV4_ROUTE_LOCAL) {
                            struct aether_ipv4_udp_packet packet = {.source_port = source_port,
                                .destination_port = destination_port, .payload = message + 7,
                                .length = payload_length};
                            for (unsigned i = 0; i < 4; ++i) {
                                packet.source[i] = source_ip[i]; packet.destination[i] = message[1 + i];
                            }
                            aether_ipv4_udp_deliver(&endpoints4, &packet);
                            response.bytes[1] = AETHER_UDP_OK;
                        } else if (route == AETHER_IPV4_ROUTE_ON_LINK || route == AETHER_IPV4_ROUTE_GATEWAY) {
                            if (aether_ipv4_neighbor_lookup(&ipv4_neighbors, next_hop, now, peer_mac)) {
                                size_t frame_size = aether_ipv4_udp_frame(mac, peer_mac, source_ip,
                                    message + 1, source_port, destination_port, 64, message + 7,
                                    payload_length, outgoing, sizeof(outgoing));
                                response.bytes[1] = frame_size && aether_call2(AETHER_SYS_NET_FRAME_SEND,
                                    (uintptr_t)outgoing, frame_size) == (int64_t)frame_size
                                    ? AETHER_UDP_OK : AETHER_UDP_IO_ERROR;
                            } else if (aether_ipv4_neighbor_failed(&ipv4_neighbors, next_hop)) {
                                response.bytes[1] = AETHER_UDP_TIMEOUT;
                            } else if (aether_ipv4_neighbor_resolve(&ipv4_neighbors, next_hop, now)) {
                                response.bytes[1] = AETHER_IPV4_UDP_NEIGHBOR_PENDING;
                            } else response.bytes[1] = AETHER_UDP_NO_ROUTE;
                        } else if (route == AETHER_IPV4_ROUTE_NO_ROUTE) {
                            response.bytes[1] = AETHER_UDP_NO_ROUTE;
                        }
                    }
                }
                struct aether_ipv4_udp_outgoing udp4 = {0};
                bool dispatch_udp4 = false;
                if (ipv4_extended) {
                    response_size = aether_ipv4_udp_command(&endpoints4, requester, message,
                        (size_t)received, now, response.bytes, &udp4, &dispatch_udp4);
                    if (dispatch_udp4) {
                        response.bytes[1] = AETHER_UDP_NO_ROUTE;
                        uint8_t source_ip[4], next_hop[4], peer_mac[6];
                        enum aether_ipv4_route_status route = dhcp4_has_lease(&dhcp4) &&
                            ipv4_acd.state == AETHER_IPV4_ACD_ACTIVE
                            ? aether_ipv4_route_select(&dhcp4.config, udp4.destination, source_ip, next_hop)
                            : AETHER_IPV4_ROUTE_NO_ROUTE;
                        if (route == AETHER_IPV4_ROUTE_LOCAL) {
                            struct aether_ipv4_udp_packet packet = {.source_port = udp4.source_port,
                                .destination_port = udp4.destination_port, .payload = udp4.payload,
                                .length = udp4.length};
                            for (unsigned i = 0; i < 4; ++i) {
                                packet.source[i] = source_ip[i]; packet.destination[i] = udp4.destination[i];
                            }
                            aether_ipv4_udp_deliver(&endpoints4, &packet);
                            response.bytes[1] = AETHER_UDP_OK;
                        } else if ((route == AETHER_IPV4_ROUTE_ON_LINK || route == AETHER_IPV4_ROUTE_GATEWAY) &&
                                   aether_ipv4_neighbor_lookup(&ipv4_neighbors, next_hop, now, peer_mac)) {
                            size_t frame_size = aether_ipv4_udp_frame(mac, peer_mac, source_ip,
                                udp4.destination, udp4.source_port, udp4.destination_port, 64,
                                udp4.payload, udp4.length, outgoing, sizeof(outgoing));
                            response.bytes[1] = frame_size && aether_call2(AETHER_SYS_NET_FRAME_SEND,
                                (uintptr_t)outgoing, frame_size) == (int64_t)frame_size
                                ? AETHER_UDP_OK : AETHER_UDP_IO_ERROR;
                        } else if (route == AETHER_IPV4_ROUTE_ON_LINK || route == AETHER_IPV4_ROUTE_GATEWAY) {
                            response.bytes[1] = aether_ipv4_neighbor_failed(&ipv4_neighbors, next_hop)
                                ? AETHER_UDP_TIMEOUT : aether_ipv4_neighbor_resolve(&ipv4_neighbors, next_hop, now)
                                    ? AETHER_IPV4_UDP_NEIGHBOR_PENDING : AETHER_UDP_NO_ROUTE;
                        }
                    }
                }
                bool dispatch_udp = false;
                bool extended_udp = received > 0 && message[0] >= AETHER_UDP_BEGIN &&
                    message[0] <= AETHER_UDP_CANCEL && (message[0] & 1u);
                /* Requests have odd operation numbers in the extended protocol. */
                if (ipv4_command) {
                    /* IPv4 command response was prepared above. */
                } else if (extended_udp) {
                    response_size = aether_udp_command(&endpoints, requester, message, (size_t)received,
                                                       now, response.bytes, &udp, &dispatch_udp);
                } else if (received > 0 && (message[0] == AETHER_UDP_BIND || message[0] == AETHER_UDP_CLOSE ||
                                            message[0] == AETHER_UDP_SEND)) {
                    response_size = sizeof(response.udp);
                    response.udp.operation = message[0] == AETHER_UDP_BIND ? AETHER_UDP_BIND_RESULT :
                        message[0] == AETHER_UDP_CLOSE ? AETHER_UDP_CLOSE_RESULT : AETHER_UDP_SEND_RESULT;
                    response.udp.status = AETHER_UDP_INVALID;
                    if (message[0] == AETHER_UDP_BIND && received == 3)
                        response.udp.status = (uint8_t)aether_udp_bind(&endpoints, requester,
                            (uint16_t)((uint16_t)message[1] << 8 | message[2]));
                    else if (message[0] == AETHER_UDP_CLOSE && received == 1)
                        response.udp.status = (uint8_t)aether_udp_close(&endpoints, requester);
                    else if (message[0] == AETHER_UDP_SEND && received >= 19 &&
                             received <= 19 + AETHER_UDP_IPC_PAYLOAD_MAX) {
                        udp.source_port = aether_udp_port(&endpoints, requester);
                        udp.destination_port = (uint16_t)((uint16_t)message[17] << 8 | message[18]);
                        udp.length = (size_t)received - 19;
                        for (unsigned i = 0; i < 16; ++i) udp.destination[i] = message[i + 1];
                        for (size_t i = 0; i < udp.length; ++i) udp.payload[i] = message[i + 19];
                        dispatch_udp = true;
                    }
                }
                if (dispatch_udp) {
                    response.udp.status = AETHER_UDP_INVALID;
                    if (udp.source_port && udp.destination_port && aether_ipv6_unicast(udp.destination)) {
                        uint8_t hop[16], peer[6];
                        unsigned route = aether_ipv6_route(&routers, &slaac, address, udp.destination,
                                                           now, udp.source, hop);
                        if (route == AETHER_ROUTE_LOCAL) {
                            response.udp.status = AETHER_UDP_OK; udp_local = true;
                        } else if (route != AETHER_ROUTE_OK) {
                            response.udp.status = AETHER_UDP_NO_ROUTE;
                        }
                        else if (aether_neighbor_lookup(&cache, hop, now, peer))
                            response.udp.status = (uint8_t)send_udp(&udp, mac, peer, routers.hop_limit,
                                                                    outgoing, sizeof(outgoing));
                        else {
                            for (unsigned i = 0; i < 16; ++i) request.address[i] = hop[i];
                            udp_result_op = response.udp.operation;
                            responding = false; resolving = true; udp_pending = true; probes = 0;
                        }
                    }
                }
                else if (ipv4_command) {
                    /* IPv4 command response was prepared above. */
                } else if (ipv4_extended || extended_udp || (received > 0 && (message[0] == AETHER_UDP_BIND ||
                         message[0] == AETHER_UDP_CLOSE || message[0] == AETHER_UDP_SEND))) {
                    /* The UDP command already produced its response. */
                } else if (received > 0 && message[0] >= AETHER_TCP_OPEN &&
                           message[0] <= AETHER_TCP_WRITE_URGENT && (message[0] & 1u)) {
                    response_size = aether_tcp_service_command(requester, message, (size_t)received,
                        &routers, &slaac, address, now, response.bytes);
                } else if (received == 8 && message[0] == AETHER_SEARCH_READ) {
                    unsigned index = message[1], offset = (unsigned)message[2] << 8 | message[3];
                    response.bytes[0] = AETHER_SEARCH_READ_RESULT;
                    response.bytes[1] = AETHER_ROUTER_INVALID;
                    response_size = 2;
                    unsigned total_search = routers.search_count +
                        (dhcp_configured(&dhcp) ? dhcp.config.search_count : 0);
                    uint32_t generation = search_generation(&routers, &dhcp);
                    if (index >= total_search) response.bytes[1] = AETHER_ROUTER_EMPTY;
                    else {
                        const char *name;
                        unsigned name_length;
                        if (index < routers.search_count) {
                            name = routers.search[index].name;
                            name_length = routers.search[index].length;
                        } else {
                            unsigned slot = index - routers.search_count;
                            name = dhcp.config.search[slot]; name_length = dhcp.config.search_length[slot];
                        }
                        if (offset > name_length ||
                            generation != ((uint32_t)message[4] << 24 | (uint32_t)message[5] << 16 |
                                           (uint32_t)message[6] << 8 | message[7])) {
                            response.bytes[1] = AETHER_ROUTER_INVALID;
                        } else {
                        unsigned count = name_length - offset;
                        if (count > 60) count = 60;
                        response.bytes[1] = AETHER_ROUTER_OK;
                        response.bytes[2] = message[2]; response.bytes[3] = message[3];
                        for (unsigned i = 0; i < count; ++i) response.bytes[4 + i] = (uint8_t)name[offset + i];
                        response_size = 4 + count;
                        }
                    }
                } else if (received == sizeof(struct aether_route_query) && message[0] == AETHER_ROUTE_QUERY) {
                    response.route = (struct aether_route_result){.operation = AETHER_ROUTE_RESULT};
                    response.route.status = (uint8_t)aether_ipv6_route(&routers, &slaac, address, message + 1,
                        now, response.route.source, response.route.next_hop);
                    response_size = sizeof(response.route);
                } else if (received == sizeof(struct aether_router_query) && message[0] == AETHER_ROUTER_QUERY) {
                    router_query(&routers, &slaac, &dhcp, &dhcp4, message, &response.router, now);
                    response_size = sizeof(response.router);
                } else if ((!resolve && !confirm) || !aether_ipv6_on_link(&routers, request.address, now)) {
                    response.neighbor.status = AETHER_NEIGHBOR_INVALID;
                } else {
                    bool self = true;
                    for (unsigned i = 0; i < 16; ++i) if (request.address[i] != address[i]) self = false;
                    for (unsigned n = 0; n < AETHER_SLAAC_COUNT; ++n) {
                        const struct aether_slaac_address *a = &slaac.addresses[n];
                        bool same = a->state != AETHER_SLAAC_EMPTY;
                        for (unsigned i = 0; i < 16; ++i) if (request.address[i] != a->address[i]) same = false;
                        if (same) self = true;
                    }
                    if (self) response.neighbor.status = AETHER_NEIGHBOR_INVALID;
                    else if (confirm) {
                        response.neighbor.status = aether_neighbor_reachability(&cache, request.address, message + 17, now)
                            ? AETHER_NEIGHBOR_OK : AETHER_NEIGHBOR_INVALID;
                        if (response.neighbor.status == AETHER_NEIGHBOR_OK)
                            for (unsigned i = 0; i < 6; ++i) response.neighbor.mac[i] = message[17 + i];
                    }
                    else if (aether_neighbor_lookup(&cache, request.address, now, response.neighbor.mac))
                        response.neighbor.status = AETHER_NEIGHBOR_OK;
                    else {
                        responding = false;
                        resolving = true;
                        probes = 0;
                    }
                }
            }
        }
        if (resolving && (!probes || now - last_probe >= aether_neighbor_retransmit_ticks(&cache))) {
            if (probes >= AETHER_NEIGHBOR_MAX_PROBES) {
                resolving = false; responding = true;
                if (udp_pending) {
                    response.udp.operation = udp_result_op; response.udp.status = AETHER_UDP_TIMEOUT;
                    response_size = sizeof(response.udp); udp_pending = false;
                } else response.neighbor.status = AETHER_NEIGHBOR_TIMEOUT;
            } else {
                size_t size = aether_neighbor_solicit(mac, address, request.address,
                                                      outgoing, sizeof(outgoing));
                if (!size || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, size) != (int64_t)size) {
                    resolving = false; responding = true;
                    if (udp_pending) {
                        response.udp.operation = udp_result_op; response.udp.status = AETHER_UDP_IO_ERROR;
                        response_size = sizeof(response.udp); udp_pending = false;
                    } else response.neighbor.status = AETHER_NEIGHBOR_IO_ERROR;
                } else {
                    ++probes;
                    last_probe = now;
                }
            }
        }
        if (responding) {
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, requester,
                                        (uintptr_t)&response, response_size);
            if (sent != -AETHER_EAGAIN) {
                responding = false;
                if (udp_local && sent == (int64_t)response_size) {
                    struct aether_udp_packet packet = {.source_port = udp.source_port,
                        .destination_port = udp.destination_port, .payload = udp.payload, .length = udp.length};
                    for (unsigned i = 0; i < 16; ++i) {
                        packet.source[i] = udp.source[i]; packet.destination[i] = udp.destination[i];
                    }
                    aether_udp_deliver(&endpoints, &packet);
                }
                udp_local = false;
            }
        }
        uint64_t length = 0;
        int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE,
                                      (uintptr_t)incoming, sizeof(incoming),
                                      (uintptr_t)&length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call1(AETHER_SYS_NET_WAIT,
                               AETHER_NET_SERVICE_WAIT_TICKS);
            continue;
        }
        if (result < 0 || (uint64_t)result != length) {
            aether_write("AETHER IPV6 CONTROL RECEIVE FAILED\n", 35);
            return 1;
        }
        const uint8_t *frame = incoming;
        size_t frame_length = (size_t)length;
        struct aether_ipv4_udp_packet ipv4_udp_packet;
        if (aether_ipv4_udp_parse(frame, frame_length, mac, &ipv4_udp_packet)) {
            if (ipv4_udp_packet.source_port == 67 && ipv4_udp_packet.destination_port == 68 &&
                dhcp4.phase != AETHER_DHCP4_IDLE) {
                uint32_t next_xid = next_dhcp4_xid(&dhcp4_fallback_xid,
                                                   dhcp4.transaction_id);
                enum aether_dhcp4_phase previous_phase = dhcp4.phase;
                bool accepted = aether_dhcp4_client_receive(&dhcp4, mac, ipv4_udp_packet.payload,
                    ipv4_udp_packet.length, next_xid, now);
                if (accepted && dhcp4.phase == AETHER_DHCP4_BOUND) {
                    if (previous_phase == AETHER_DHCP4_REQUESTING) {
                        aether_ipv4_acd_start(&ipv4_acd, dhcp4.config.address, now);
                    } else {
                        aether_write("AETHER DHCP4 LEASE RENEWED\n", 27);
                    }
                }
            } else if (ipv4_acd.state == AETHER_IPV4_ACD_ACTIVE && dhcp4_has_lease(&dhcp4) &&
                       ipv4_udp_packet.destination_port != 67 && ipv4_udp_packet.destination_port != 68 &&
                       ipv4_udp_packet.destination[0] == dhcp4.config.address[0] &&
                       ipv4_udp_packet.destination[1] == dhcp4.config.address[1] &&
                       ipv4_udp_packet.destination[2] == dhcp4.config.address[2] &&
                       ipv4_udp_packet.destination[3] == dhcp4.config.address[3]) {
                aether_ipv4_udp_deliver(&endpoints4, &ipv4_udp_packet);
            }
            continue;
        }
        struct aether_arp_packet arp_packet;
        if (aether_arp_parse(frame, frame_length, &arp_packet)) {
            aether_ipv4_neighbor_learn(&ipv4_neighbors, &arp_packet, now);
            if (aether_ipv4_acd_receive(&ipv4_acd, mac, &arp_packet)) {
                aether_write("AETHER DHCP4 ADDRESS CONFLICT\n", sizeof("AETHER DHCP4 ADDRESS CONFLICT\n") - 1);
                aether_dhcp4_client_decline(&dhcp4, now);
            }
            continue;
        }
        size_t reassembled_length = 0;
        const uint8_t *reassembled = NULL;
        enum aether_ipv6_reassembly_result reassembly_result =
            aether_ipv6_reassembly_feed(&reassembly, incoming, frame_length, now,
                                        atomic_reassembled, sizeof(atomic_reassembled),
                                        &reassembled, &reassembled_length);
        if (reassembly_result == AETHER_IPV6_REASSEMBLY_PENDING ||
            reassembly_result == AETHER_IPV6_REASSEMBLY_DROPPED ||
            reassembly_result == AETHER_IPV6_REASSEMBLY_NO_SPACE) continue;
        if (reassembly_result == AETHER_IPV6_REASSEMBLY_COMPLETE) {
            frame = reassembled;
            frame_length = reassembled_length;
        }
        if (aether_router_advertisement(&routers, frame, frame_length, mac, address, now)) {
            if (routers.last_ra_has_link_address)
                aether_neighbor_learn_stale(&cache, routers.last_ra_source,
                                            routers.last_ra_link_address, now);
            update_neighbor_timers(&cache, routers.reachable_ms, routers.retrans_ms, now);
            aether_slaac_advertisement_iid(&slaac, frame, frame_length,
                                           stable_iid, &iid_context, now);
            if ((routers.managed_config && dhcp.phase != AETHER_DHCP6_SOLICITING &&
                 dhcp.phase != AETHER_DHCP6_REQUESTING && !dhcp_has_lease(&dhcp)) ||
                (!routers.managed_config && routers.other_config && dhcp.phase == AETHER_DHCP6_IDLE)) {
                uint32_t iaid = (uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 |
                                (uint32_t)mac[4] << 8 | mac[5];
                aether_dhcp6_client_start(&dhcp, mac, iaid,
                    random_xid((uint32_t)now), routers.managed_config, routers.other_config, now);
            }
            continue;
        }
        aether_slaac_receive(&slaac, frame, frame_length, mac);
        (void)aether_slaac_retry_duplicates(&slaac, stable_iid, &iid_context);
        if (resolving && aether_neighbor_advertisement(frame, frame_length, mac, address,
                                                        request.address, response.neighbor.mac)) {
            aether_neighbor_confirm(&cache, request.address, response.neighbor.mac, now);
            if (udp_pending) {
                unsigned status = send_udp(&udp, mac, response.neighbor.mac, routers.hop_limit, outgoing, sizeof(outgoing));
                response.udp.operation = udp_result_op; response.udp.status = (uint8_t)status;
                response_size = sizeof(response.udp); udp_pending = false;
            } else response.neighbor.status = AETHER_NEIGHBOR_OK;
            resolving = false; responding = true;
            continue;
        }
        if (aether_tcp_service_neighbor(&cache, frame, frame_length, mac, address, now)) continue;
        if (aether_neighbor_refresh(&cache, frame, frame_length, mac, address, now)) continue;
        struct aether_ipv6_packet_too_big packet_too_big;
        bool is_packet_too_big = aether_ipv6_packet_too_big_parse(frame, frame_length,
            mac, address, &packet_too_big);
        for (unsigned i = 0; !is_packet_too_big && i < AETHER_SLAAC_COUNT; ++i) {
            const struct aether_slaac_address *a = &slaac.addresses[i];
            if (a->state == AETHER_SLAAC_PREFERRED || a->state == AETHER_SLAAC_DEPRECATED)
                is_packet_too_big = aether_ipv6_packet_too_big_parse(frame, frame_length,
                    mac, a->address, &packet_too_big);
        }
        if (is_packet_too_big) {
            (void)aether_tcp_service_packet_too_big(&packet_too_big, &routers, now);
            continue;
        }
        struct aether_tcp_segment tcp_packet;
        if (aether_tcp_parse(frame, frame_length, mac, &tcp_packet)) {
            aether_tcp_service_input(&tcp_packet, &routers, &slaac, address, now);
            continue;
        }
        struct aether_udp_packet packet;
        if (aether_udp_parse(frame, frame_length, mac, &packet)) {
            bool local_link_address = true;
            for (unsigned i = 0; i < 16; ++i) if (packet.destination[i] != address[i]) local_link_address = false;
            if (packet.source_port == 547 && packet.destination_port == 546 && local_link_address &&
                aether_ipv6_unicast(packet.source) &&
                (dhcp.phase == AETHER_DHCP6_SOLICITING || dhcp.phase == AETHER_DHCP6_REQUESTING ||
                 dhcp.phase == AETHER_DHCP6_INFORMATION || dhcp.phase == AETHER_DHCP6_RENEWING ||
                 dhcp.phase == AETHER_DHCP6_REBINDING)) {
                uint32_t next_xid = random_xid(dhcp.transaction_id);
                bool had_old_lease = dhcp_has_lease(&dhcp);
                uint8_t old_lease[16];
                if (had_old_lease)
                    for (unsigned i = 0; i < 16; ++i) old_lease[i] = dhcp.offer.address[i];
                if (aether_dhcp6_client_receive(&dhcp, mac, packet.payload, packet.length, next_xid, now) &&
                    dhcp.phase == AETHER_DHCP6_BOUND && dhcp.config.offer.has_address) {
                    bool same_address = true;
                    for (unsigned i = 0; i < 16; ++i)
                        if (had_old_lease && old_lease[i] != dhcp.config.offer.address[i]) same_address = false;
                    if (had_old_lease && !same_address &&
                        !aether_slaac_dhcp_address(&slaac, old_lease, 0, 0, now)) return 1;
                    if (!aether_slaac_dhcp_address(&slaac, dhcp.config.offer.address,
                            dhcp.config.offer.preferred_seconds, dhcp.config.offer.valid_seconds, now)) {
                        aether_write("AETHER DHCP ADDRESS INSTALL FAILED\n", 36);
                        return 1;
                    }
                }
                continue;
            }
            uint8_t source[16], hop[16];
            static const uint8_t loopback[16] = {[15] = 1};
            bool wire_loopback = true;
            for (unsigned i = 0; i < 16; ++i) if (packet.destination[i] != loopback[i]) wire_loopback = false;
            if (aether_ipv6_unicast(packet.source) &&
                !wire_loopback &&
                aether_ipv6_route(&routers, &slaac, address, packet.destination, now, source, hop) == AETHER_ROUTE_LOCAL)
                aether_udp_deliver(&endpoints, &packet);
            continue;
        }
        size_t reply_length = 0;
        bool reply = aether_ipv6_control_reply(frame, frame_length, mac, address,
                                                outgoing, sizeof(outgoing), &reply_length);
        for (unsigned i = 0; !reply && i < AETHER_SLAAC_COUNT; ++i) {
            const struct aether_slaac_address *a = &slaac.addresses[i];
            if (a->state == AETHER_SLAAC_PREFERRED || a->state == AETHER_SLAAC_DEPRECATED)
                reply = aether_ipv6_control_reply(frame, frame_length, mac, a->address,
                                                 outgoing, sizeof(outgoing), &reply_length);
        }
        if (!reply) continue;
        result = aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, reply_length);
        if (result != (int64_t)reply_length) {
            aether_write("AETHER IPV6 CONTROL SEND FAILED\n", 32);
            return 1;
        }
    }
}
