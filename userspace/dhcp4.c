#include "dhcp4.h"

enum {
    DHCP4_BOOTREQUEST = 1,
    DHCP4_BOOTREPLY = 2,
    DHCP4_DISCOVER = 1,
    DHCP4_OFFER = 2,
    DHCP4_REQUEST = 3,
    DHCP4_DECLINE = 4,
    DHCP4_ACK = 5,
    DHCP4_NAK = 6,
    OPT_PAD = 0,
    OPT_SUBNET_MASK = 1,
    OPT_ROUTER = 3,
    OPT_DNS = 6,
    OPT_REQUESTED_IP = 50,
    OPT_LEASE_TIME = 51,
    OPT_MESSAGE_TYPE = 53,
    OPT_SERVER_ID = 54,
    OPT_PARAMETER_LIST = 55,
    OPT_CLIENT_ID = 61,
    OPT_RENEWAL_TIME = 58,
    OPT_REBINDING_TIME = 59,
    OPT_END = 255,
    BOOTP_FIXED_SIZE = 236,
    DHCP_COOKIE_SIZE = 4,
    DHCP_OPTIONS_OFFSET = 240
};

static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static void write16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static void write32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static void copy(uint8_t *destination, const uint8_t *source, size_t length) {
    for (size_t i = 0; i < length; ++i) destination[i] = source[i];
}

static bool equal(const uint8_t *a, const uint8_t *b, size_t length) {
    for (size_t i = 0; i < length; ++i) if (a[i] != b[i]) return false;
    return true;
}

static bool zero(const uint8_t *p, size_t length) {
    for (size_t i = 0; i < length; ++i) if (p[i]) return false;
    return true;
}

static bool unicast4(const uint8_t ip[4]) {
    return !zero(ip, 4) && ip[0] < 224 && ip[0] != 127;
}

static bool valid_mask(const uint8_t mask[4]) {
    bool saw_zero = false;
    unsigned ones = 0;
    for (unsigned i = 0; i < 4; ++i) {
        for (int bit = 7; bit >= 0; --bit) {
            bool set = (mask[i] & (1u << bit)) != 0;
            if (set && saw_zero) return false;
            if (set) ++ones;
            else saw_zero = true;
        }
    }
    return ones != 0;
}

static bool append_option(uint8_t *out, size_t capacity, size_t *offset,
                          uint8_t code, const uint8_t *value, size_t length) {
    if (!out || !offset || length > 255 || *offset > capacity ||
        capacity - *offset < length + 2) return false;
    out[(*offset)++] = code;
    out[(*offset)++] = (uint8_t)length;
    if (length) copy(out + *offset, value, length);
    *offset += length;
    return true;
}

static size_t build_request(const struct aether_dhcp4_client *client, const uint8_t mac[6],
                            uint64_t now, uint8_t *out, size_t capacity) {
    if (!client || !mac || !out || capacity < AETHER_DHCP4_MESSAGE_MAX ||
        zero(mac, 6) || (mac[0] & 1u)) return 0;
    for (size_t i = 0; i < DHCP_OPTIONS_OFFSET; ++i) out[i] = 0;
    out[0] = DHCP4_BOOTREQUEST;
    out[1] = 1;
    out[2] = 6;
    write32(out + 4, client->transaction_id);
    uint64_t elapsed = now > client->exchange_started
        ? (now - client->exchange_started) / AETHER_DHCP4_TICKS_PER_SECOND : 0;
    write16(out + 8, elapsed > UINT16_MAX ? UINT16_MAX : (uint16_t)elapsed);
    bool broadcast = client->phase == AETHER_DHCP4_DISCOVERING ||
                     client->phase == AETHER_DHCP4_REQUESTING ||
                     client->phase == AETHER_DHCP4_REBINDING ||
                     client->phase == AETHER_DHCP4_DECLINING;
    if (broadcast) write16(out + 10, 0x8000);
    if (client->phase == AETHER_DHCP4_RENEWING || client->phase == AETHER_DHCP4_REBINDING)
        copy(out + 12, client->config.address, 4);
    copy(out + 28, mac, 6);
    out[236] = 99; out[237] = 130; out[238] = 83; out[239] = 99;

    size_t offset = DHCP_OPTIONS_OFFSET;
    uint8_t message_type = client->phase == AETHER_DHCP4_DISCOVERING ? DHCP4_DISCOVER :
        client->phase == AETHER_DHCP4_DECLINING ? DHCP4_DECLINE : DHCP4_REQUEST;
    if (!append_option(out, capacity, &offset, OPT_MESSAGE_TYPE, &message_type, 1)) return 0;
    uint8_t client_id[7] = {1};
    copy(client_id + 1, mac, 6);
    if (!append_option(out, capacity, &offset, OPT_CLIENT_ID, client_id, sizeof(client_id))) return 0;
    if (client->phase == AETHER_DHCP4_REQUESTING || client->phase == AETHER_DHCP4_DECLINING) {
        if (!append_option(out, capacity, &offset, OPT_REQUESTED_IP,
                           client->offer.address, 4) ||
            !append_option(out, capacity, &offset, OPT_SERVER_ID,
                           client->offer.server, 4)) return 0;
    }
    static const uint8_t requested[] = {
        OPT_SUBNET_MASK, OPT_ROUTER, OPT_DNS, OPT_LEASE_TIME,
        OPT_SERVER_ID, OPT_RENEWAL_TIME, OPT_REBINDING_TIME
    };
    if (!append_option(out, capacity, &offset, OPT_PARAMETER_LIST,
                       requested, sizeof(requested)) || offset >= AETHER_DHCP4_MESSAGE_MAX)
        return 0;
    while (offset + 1 < AETHER_DHCP4_MESSAGE_MAX) out[offset++] = OPT_PAD;
    out[offset++] = OPT_END;
    return offset;
}

static bool parse_options(const uint8_t *message, size_t length, uint8_t *message_type,
                          const uint8_t mac[6], struct aether_dhcp4_config *config) {
    if (length < AETHER_DHCP4_MESSAGE_MAX || message[236] != 99 || message[237] != 130 ||
        message[238] != 83 || message[239] != 99) return false;
    bool got_type = false, got_server = false, got_mask = false, got_lease = false;
    bool got_t1 = false, got_t2 = false, got_client_id = false;
    bool got_router = false, got_dns = false;
    struct aether_dhcp4_config parsed = {0};
    copy(parsed.address, message + 16, 4);
    size_t offset = DHCP_OPTIONS_OFFSET;
    bool ended = false;
    while (offset < length) {
        uint8_t code = message[offset++];
        if (code == OPT_PAD) continue;
        if (code == OPT_END) { ended = true; break; }
        if (offset >= length) return false;
        uint8_t size = message[offset++];
        if (size > length - offset) return false;
        const uint8_t *value = message + offset;
        switch (code) {
        case OPT_MESSAGE_TYPE:
            if (got_type || size != 1) return false;
            *message_type = value[0]; got_type = true;
            break;
        case OPT_SERVER_ID:
            if (got_server || size != 4 || !unicast4(value)) return false;
            copy(parsed.server, value, 4); got_server = true;
            break;
        case OPT_SUBNET_MASK:
            if (got_mask || size != 4 || !valid_mask(value)) return false;
            copy(parsed.netmask, value, 4); got_mask = true;
            break;
        case OPT_ROUTER:
            if (got_router || size < 4 || size % 4) return false;
            for (size_t i = 0; i < size; i += 4) if (!unicast4(value + i)) return false;
            if (!unicast4(value)) return false;
            copy(parsed.router, value, 4); got_router = true;
            break;
        case OPT_DNS:
            if (got_dns || size % 4) return false;
            got_dns = true;
            parsed.dns_count = 0;
            for (size_t i = 0; i < size && parsed.dns_count < AETHER_DHCP4_DNS_MAX; i += 4) {
                if (!unicast4(value + i)) continue;
                bool duplicate = false;
                for (unsigned n = 0; n < parsed.dns_count; ++n)
                    if (equal(parsed.dns[n], value + i, 4)) duplicate = true;
                if (!duplicate) copy(parsed.dns[parsed.dns_count++], value + i, 4);
            }
            break;
        case OPT_LEASE_TIME:
            if (got_lease || size != 4 || !read32(value)) return false;
            parsed.lease_seconds = read32(value); got_lease = true;
            break;
        case OPT_RENEWAL_TIME:
            if (got_t1 || size != 4) return false;
            parsed.renew_seconds = read32(value); got_t1 = true;
            break;
        case OPT_REBINDING_TIME:
            if (got_t2 || size != 4) return false;
            parsed.rebind_seconds = read32(value); got_t2 = true;
            break;
        case OPT_CLIENT_ID:
            if (got_client_id || size != 7 || value[0] != 1 || !equal(value + 1, mac, 6))
                return false;
            got_client_id = true;
            break;
        default:
            break;
        }
        offset += size;
    }
    if (!ended || !got_type || !got_server) return false;
    if (*message_type == DHCP4_OFFER || *message_type == DHCP4_ACK) {
        if (!unicast4(parsed.address) || !got_mask || !got_lease) return false;
        if (!got_t1) parsed.renew_seconds = parsed.lease_seconds / 2;
        if (!got_t2) parsed.rebind_seconds = (uint32_t)((uint64_t)parsed.lease_seconds * 7 / 8);
        if (!parsed.renew_seconds || parsed.renew_seconds >= parsed.rebind_seconds ||
            parsed.rebind_seconds >= parsed.lease_seconds) return false;
    }
    *config = parsed;
    return true;
}

static bool parse_response(const uint8_t *message, size_t length, const uint8_t mac[6],
                           uint32_t xid, uint8_t *message_type,
                           struct aether_dhcp4_config *config) {
    if (!message || !mac || !message_type || !config || length < AETHER_DHCP4_MESSAGE_MAX ||
        message[0] != DHCP4_BOOTREPLY || message[1] != 1 || message[2] != 6 ||
        read32(message + 4) != xid || !equal(message + 28, mac, 6)) return false;
    return parse_options(message, length, message_type, mac, config);
}

static void begin_exchange(struct aether_dhcp4_client *client, uint64_t now) {
    client->exchange_started = now;
    client->next_transmission = now;
    client->retransmission_ticks = 100;
    client->transmissions = 0;
}

void aether_dhcp4_start(struct aether_dhcp4_client *client, uint32_t xid, uint64_t now) {
    if (!client) return;
    *client = (struct aether_dhcp4_client){
        .phase = AETHER_DHCP4_DISCOVERING,
        .transaction_id = xid
    };
    begin_exchange(client, now);
}

void aether_dhcp4_client_decline(struct aether_dhcp4_client *client, uint64_t now) {
    if (!client || (client->phase != AETHER_DHCP4_BOUND &&
                    client->phase != AETHER_DHCP4_RENEWING &&
                    client->phase != AETHER_DHCP4_REBINDING)) return;
    client->phase = AETHER_DHCP4_DECLINING;
    client->exchange_started = now;
    client->next_transmission = now;
    client->transmissions = 0;
    client->retransmission_ticks = 0;
}

static void set_lease_times(struct aether_dhcp4_client *client, uint64_t now) {
    uint64_t duration = (uint64_t)client->config.lease_seconds * AETHER_DHCP4_TICKS_PER_SECOND;
    client->lease_expires = now + duration;
    client->renew_at = now + (uint64_t)client->config.renew_seconds * AETHER_DHCP4_TICKS_PER_SECOND;
    client->rebind_at = now + (uint64_t)client->config.rebind_seconds * AETHER_DHCP4_TICKS_PER_SECOND;
}

size_t aether_dhcp4_client_tick(struct aether_dhcp4_client *client,
                                const uint8_t mac[6], uint64_t now,
                                uint32_t next_xid,
                                uint8_t *message, size_t capacity) {
    if (!client || !mac || !message || client->phase == AETHER_DHCP4_IDLE) return 0;
    if (client->phase == AETHER_DHCP4_DECLINING && client->transmissions &&
        now >= client->next_transmission) {
        if (next_xid == client->transaction_id) ++next_xid;
        aether_dhcp4_start(client, next_xid, now);
    }
    if ((client->phase == AETHER_DHCP4_BOUND || client->phase == AETHER_DHCP4_RENEWING ||
         client->phase == AETHER_DHCP4_REBINDING) && now >= client->lease_expires) {
        if (next_xid == client->transaction_id) ++next_xid;
        aether_dhcp4_start(client, next_xid, now);
    } else if (client->phase == AETHER_DHCP4_BOUND && now >= client->rebind_at) {
        if (next_xid == client->transaction_id) ++next_xid;
        client->transaction_id = next_xid;
        client->phase = AETHER_DHCP4_REBINDING;
        begin_exchange(client, now);
    } else if (client->phase == AETHER_DHCP4_BOUND && now >= client->renew_at) {
        if (next_xid == client->transaction_id) ++next_xid;
        client->transaction_id = next_xid;
        client->phase = AETHER_DHCP4_RENEWING;
        begin_exchange(client, now);
    } else if (client->phase == AETHER_DHCP4_RENEWING && now >= client->rebind_at) {
        if (next_xid == client->transaction_id) ++next_xid;
        client->transaction_id = next_xid;
        client->phase = AETHER_DHCP4_REBINDING;
        begin_exchange(client, now);
    }
    if (client->phase == AETHER_DHCP4_BOUND) return 0;
    if (now < client->next_transmission) return 0;
    size_t length = build_request(client, mac, now, message, capacity);
    if (!length) return 0;
    uint32_t delay = client->retransmission_ticks ? client->retransmission_ticks : 100;
    client->next_transmission = now + delay;
    if (client->phase == AETHER_DHCP4_DECLINING) {
        client->next_transmission = now + 10u * AETHER_DHCP4_TICKS_PER_SECOND;
        client->transmissions = 1;
        return length;
    }
    if (delay < 6400) {
        delay *= 2;
        client->retransmission_ticks = delay > 6400 ? 6400 : delay;
    }
    ++client->transmissions;
    return length;
}

bool aether_dhcp4_client_receive(struct aether_dhcp4_client *client,
                                 const uint8_t mac[6], const uint8_t *message,
                                 size_t length, uint32_t next_xid, uint64_t now) {
    if (!client || !mac || !message || client->phase == AETHER_DHCP4_IDLE)
        return false;
    uint8_t type = 0;
    struct aether_dhcp4_config config;
    if (!parse_response(message, length, mac, client->transaction_id, &type, &config)) return false;

    if (client->phase == AETHER_DHCP4_DISCOVERING && type == DHCP4_OFFER) {
        client->offer = config;
        client->phase = AETHER_DHCP4_REQUESTING;
        begin_exchange(client, now);
        return true;
    }

    bool acquisition = client->phase == AETHER_DHCP4_REQUESTING;
    bool renewing = client->phase == AETHER_DHCP4_RENEWING;
    bool rebinding = client->phase == AETHER_DHCP4_REBINDING;
    if (!(acquisition || renewing || rebinding) || (type != DHCP4_ACK && type != DHCP4_NAK))
        return false;
    if (!rebinding && !equal(config.server, client->offer.server, 4)) return false;
    if (type == DHCP4_NAK) {
        if (next_xid == client->transaction_id) ++next_xid;
        aether_dhcp4_start(client, next_xid, now);
        return true;
    }
    if (acquisition && !equal(config.address, client->offer.address, 4)) return false;
    if (renewing || rebinding) {
        if (!equal(config.address, client->config.address, 4)) return false;
    }
    client->config = config;
    client->offer = config;
    client->phase = AETHER_DHCP4_BOUND;
    set_lease_times(client, now);
    client->next_transmission = 0;
    client->retransmission_ticks = 0;
    client->transmissions = 0;
    return true;
}
