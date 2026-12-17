#include "include/aether.h"
#include "ipv6_control.h"
#include "ipv6_neighbor.h"
#include "ipv6_router.h"
#include "ipv6_slaac.h"
#include "ipv6_route.h"
#include "include/neighbor_protocol.h"
#include "include/router_protocol.h"

static void put32(uint8_t out[4], uint32_t value) {
    out[0] = (uint8_t)(value >> 24); out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8); out[3] = (uint8_t)value;
}

static void router_query(const struct aether_router_state *state, const struct aether_slaac *slaac, const uint8_t *query,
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
    uint8_t incoming[AETHER_NET_MAX_FRAME], outgoing[AETHER_NET_MAX_FRAME];
    if (aether_call1(AETHER_SYS_NET_GET_MAC, (uintptr_t)mac) != 0) {
        aether_write("AETHER IPV6 CONTROL NO NETWORK\n", 31);
        return 1;
    }
    aether_ipv6_link_local(mac, address);
    size_t probe_length = aether_ipv6_dad_probe(mac, address, outgoing, sizeof(outgoing));
    if (!probe_length || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing,
                                     probe_length) != (int64_t)probe_length) {
        aether_write("AETHER IPV6 DAD SEND FAILED\n", 28);
        return 1;
    }
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started < AETHER_CLOCK_HZ) {
        uint64_t length = 0;
        int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE, (uintptr_t)incoming,
                                      sizeof(incoming), (uintptr_t)&length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result < 0 || (uint64_t)result != length) return 1;
        if (aether_ipv6_dad_conflict(incoming, (size_t)length, mac, address)) {
            aether_write("AETHER IPV6 DAD DUPLICATE\n", 25);
            return 1;
        }
    }
    aether_write("AETHER IPV6 CONTROL READY\n", 26);
    struct aether_router_state routers = {.mtu = 1500, .reachable_ms = 30000,
                                          .retrans_ms = 1000, .hop_limit = 64};
    struct aether_slaac slaac = {0};
    unsigned router_probes = 0;
    uint64_t router_last = 0;
    struct aether_neighbor_cache cache = {0};
    struct aether_neighbor_request request;
    uint8_t message[64];
    union {
        struct aether_neighbor_result neighbor;
        struct aether_router_result router;
        struct aether_route_result route;
    } response = {0};
    size_t response_size = sizeof(response.neighbor);
    uint64_t requester = 0, last_probe = 0;
    unsigned probes = 0;
    bool resolving = false, responding = false;
    for (;;) {
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        aether_router_expire(&routers, now);
        aether_slaac_tick(&slaac, now);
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
                if (received == sizeof(struct aether_route_query) && message[0] == AETHER_ROUTE_QUERY) {
                    response.route = (struct aether_route_result){.operation = AETHER_ROUTE_RESULT};
                    response.route.status = (uint8_t)aether_ipv6_route(&routers, &slaac, address, message + 1,
                        now, response.route.source, response.route.next_hop);
                    response_size = sizeof(response.route);
                } else if (received == sizeof(struct aether_router_query) && message[0] == AETHER_ROUTER_QUERY) {
                    router_query(&routers, &slaac, message, &response.router, now);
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
        if (resolving && (!probes || now - last_probe >= AETHER_NEIGHBOR_RETRY_TICKS)) {
            if (probes >= AETHER_NEIGHBOR_MAX_PROBES) {
                resolving = false; responding = true;
                response.neighbor.status = AETHER_NEIGHBOR_TIMEOUT;
            } else {
                size_t size = aether_neighbor_solicit(mac, address, request.address,
                                                      outgoing, sizeof(outgoing));
                if (!size || aether_call2(AETHER_SYS_NET_FRAME_SEND, (uintptr_t)outgoing, size) != (int64_t)size) {
                    resolving = false; responding = true;
                    response.neighbor.status = AETHER_NEIGHBOR_IO_ERROR;
                } else {
                    ++probes;
                    last_probe = now;
                }
            }
        }
        if (responding) {
            int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, requester,
                                        (uintptr_t)&response, response_size);
            if (sent != -AETHER_EAGAIN) responding = false;
        }
        uint64_t length = 0;
        int64_t result = aether_call3(AETHER_SYS_NET_FRAME_RECEIVE,
                                      (uintptr_t)incoming, sizeof(incoming),
                                      (uintptr_t)&length);
        if (result == -AETHER_EAGAIN) {
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (result < 0 || (uint64_t)result != length) {
            aether_write("AETHER IPV6 CONTROL RECEIVE FAILED\n", 35);
            return 1;
        }
        if (aether_router_advertisement(&routers, incoming, (size_t)length, mac, address, now)) {
            aether_slaac_advertisement(&slaac, incoming, (size_t)length, address, now);
            continue;
        }
        aether_slaac_receive(&slaac, incoming, (size_t)length, mac);
        if (resolving && aether_neighbor_advertisement(incoming, (size_t)length, mac, address,
                                                        request.address, response.neighbor.mac)) {
            aether_neighbor_confirm(&cache, request.address, response.neighbor.mac, now);
            response.neighbor.status = AETHER_NEIGHBOR_OK;
            resolving = false; responding = true;
            continue;
        }
        if (aether_neighbor_refresh(&cache, incoming, (size_t)length, mac, address, now)) continue;
        size_t reply_length = 0;
        bool reply = aether_ipv6_control_reply(incoming, (size_t)length, mac, address,
                                                outgoing, sizeof(outgoing), &reply_length);
        for (unsigned i = 0; !reply && i < AETHER_SLAAC_COUNT; ++i) {
            const struct aether_slaac_address *a = &slaac.addresses[i];
            if (a->state == AETHER_SLAAC_PREFERRED || a->state == AETHER_SLAAC_DEPRECATED)
                reply = aether_ipv6_control_reply(incoming, (size_t)length, mac, a->address,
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
