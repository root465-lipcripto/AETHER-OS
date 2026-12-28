#include "dhcp6.h"

enum { DHCP6_SOLICIT = 1, DHCP6_ADVERTISE = 2, DHCP6_REQUEST = 3,
       DHCP6_RENEW = 5, DHCP6_REBIND = 6,
       DHCP6_REPLY = 7, DHCP6_INFORMATION_REQUEST = 11 };
enum { OPT_CLIENT_ID = 1, OPT_SERVER_ID = 2, OPT_IA_NA = 3,
       OPT_IAADDR = 5, OPT_ORO = 6, OPT_ELAPSED_TIME = 8, OPT_STATUS = 13,
       OPT_DNS_SERVERS = 23, OPT_DOMAIN_LIST = 24, OPT_INF_MAX_RT = 26,
       OPT_INFORMATION_REFRESH = 32 };

static uint16_t read16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t read32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void write16(uint8_t *p, uint16_t n) { p[0] = (uint8_t)(n >> 8); p[1] = (uint8_t)n; }
static void write24(uint8_t *p, uint32_t n) {
    p[0] = (uint8_t)(n >> 16); p[1] = (uint8_t)(n >> 8); p[2] = (uint8_t)n;
}
static void write32(uint8_t *p, uint32_t n) {
    p[0] = (uint8_t)(n >> 24); p[1] = (uint8_t)(n >> 16);
    p[2] = (uint8_t)(n >> 8); p[3] = (uint8_t)n;
}
static bool equal(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
static bool zero(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) if (p[i]) return false;
    return true;
}
static bool valid_unicast(const uint8_t address[16]) {
    return !zero(address, 16) && address[0] != 0xff;
}
static bool xid_valid(uint32_t xid) { return xid <= 0xffffffu; }
static bool put_option(uint8_t *out, size_t capacity, size_t *offset,
                       uint16_t code, const uint8_t *value, size_t length) {
    if (!out || !offset || length > UINT16_MAX || *offset > capacity ||
        capacity - *offset < 4 || length > capacity - *offset - 4) return false;
    write16(out + *offset, code); write16(out + *offset + 2, (uint16_t)length);
    for (size_t i = 0; i < length; ++i) out[*offset + 4 + i] = value[i];
    *offset += 4 + length;
    return true;
}
static size_t make_message(uint8_t type, uint32_t xid, const uint8_t mac[6],
                           uint32_t iaid, const struct aether_dhcp6_offer *offer,
                           uint16_t elapsed, bool include_address, bool include_server, bool include_ia,
                           bool information_request,
                           uint8_t *out, size_t capacity) {
    if (!mac || !out || !xid_valid(xid) || capacity < 4 || (include_address &&
        (!offer || !offer->server_id_length || offer->server_id_length > AETHER_DHCP6_DUID_MAX ||
         !offer->has_address || !offer->valid_seconds))) return 0;
    out[0] = type; write24(out + 1, xid);
    size_t offset = 4;
    uint8_t duid[10] = {0, 3, 0, 1};
    for (unsigned i = 0; i < 6; ++i) duid[4 + i] = mac[i];
    if (!put_option(out, capacity, &offset, OPT_CLIENT_ID, duid, sizeof(duid))) return 0;
    uint8_t elapsed_value[2]; write16(elapsed_value, elapsed);
    if (!put_option(out, capacity, &offset, OPT_ELAPSED_TIME, elapsed_value, sizeof(elapsed_value))) return 0;
    if (include_server && (!offer || !offer->server_id_length ||
        offer->server_id_length > AETHER_DHCP6_DUID_MAX ||
        !put_option(out, capacity, &offset, OPT_SERVER_ID,
                                    offer->server_id, offer->server_id_length))) return 0;
    if (include_ia) {
        uint8_t ia[40] = {0};
        write32(ia, iaid);
        if (include_address && offer) {
            write32(ia + 4, offer->t1_seconds);
            write32(ia + 8, offer->t2_seconds);
        }
        size_t ia_length = 12;
        if (include_address) {
            write16(ia + 12, OPT_IAADDR); write16(ia + 14, 24);
            for (unsigned i = 0; i < 16; ++i) ia[16 + i] = offer->address[i];
            write32(ia + 32, offer->preferred_seconds);
            write32(ia + 36, offer->valid_seconds);
            ia_length = 40;
        }
        if (!put_option(out, capacity, &offset, OPT_IA_NA, ia, ia_length)) return 0;
    }
    const uint8_t stateful_oro[4] = {0, OPT_DNS_SERVERS, 0, OPT_DOMAIN_LIST};
    const uint8_t stateless_oro[8] = {0, OPT_DNS_SERVERS, 0, OPT_DOMAIN_LIST,
                                      0, OPT_INF_MAX_RT, 0, OPT_INFORMATION_REFRESH};
    if (!put_option(out, capacity, &offset, OPT_ORO,
                    information_request ? stateless_oro : stateful_oro,
                    information_request ? sizeof(stateless_oro) : sizeof(stateful_oro))) return 0;
    return offset;
}

size_t aether_dhcp6_solicit(const uint8_t mac[6], uint32_t xid, uint32_t iaid,
                            uint16_t elapsed, uint8_t *message, size_t capacity) {
    return make_message(DHCP6_SOLICIT, xid, mac, iaid, 0, elapsed, false, false, true,
                        false, message, capacity);
}
size_t aether_dhcp6_request(const uint8_t mac[6], uint32_t xid, uint32_t iaid,
                            uint16_t elapsed, const struct aether_dhcp6_offer *offer,
                            uint8_t *message, size_t capacity) {
    return make_message(DHCP6_REQUEST, xid, mac, iaid, offer, elapsed, true, true, true, false,
                        message, capacity);
}
size_t aether_dhcp6_renew(const uint8_t mac[6], uint32_t xid, uint32_t iaid,
                          uint16_t elapsed, const struct aether_dhcp6_offer *lease,
                          uint8_t *message, size_t capacity) {
    return make_message(DHCP6_RENEW, xid, mac, iaid, lease, elapsed, true, true, true,
                        false, message, capacity);
}
size_t aether_dhcp6_rebind(const uint8_t mac[6], uint32_t xid, uint32_t iaid,
                           uint16_t elapsed, const struct aether_dhcp6_offer *lease,
                           uint8_t *message, size_t capacity) {
    return make_message(DHCP6_REBIND, xid, mac, iaid, lease, elapsed, true, false, true,
                        false, message, capacity);
}
size_t aether_dhcp6_information_request(const uint8_t mac[6], uint32_t xid,
                            uint16_t elapsed, uint8_t *message, size_t capacity) {
    return make_message(DHCP6_INFORMATION_REQUEST, xid, mac, 0, 0, elapsed, false, false, false, true,
                        message, capacity);
}

static bool match_client(const uint8_t *value, size_t length, const uint8_t mac[6]) {
    return length == 10 && value[0] == 0 && value[1] == 3 && value[2] == 0 && value[3] == 1 &&
        equal(value + 4, mac, 6);
}
static bool parse_ia(const uint8_t *value, size_t length, uint32_t iaid,
                     struct aether_dhcp6_offer *offer) {
    if (length < 12 || read32(value) != iaid) return false;
    uint32_t t1 = read32(value + 4), t2 = read32(value + 8);
    if (t1 && t2 && t1 > t2) return false;
    offer->t1_seconds = t1; offer->t2_seconds = t2;
    bool got_address = false;
    for (size_t offset = 12; offset < length;) {
        if (length - offset < 4) return false;
        uint16_t code = read16(value + offset), size = read16(value + offset + 2);
        offset += 4;
        if (size > length - offset) return false;
        if (code == OPT_IAADDR) {
            if (got_address || size < 24 || !valid_unicast(value + offset)) return false;
            uint32_t preferred = read32(value + offset + 16);
            uint32_t valid = read32(value + offset + 20);
            if (!valid || preferred > valid) return false;
            for (unsigned i = 0; i < 16; ++i) offer->address[i] = value[offset + i];
            offer->preferred_seconds = preferred; offer->valid_seconds = valid;
            for (size_t nested = 24; nested < size;) {
                if (size - nested < 4) return false;
                uint16_t nested_code = read16(value + offset + nested);
                uint16_t nested_size = read16(value + offset + nested + 2);
                nested += 4;
                if (nested_size > size - nested || (nested_code == OPT_STATUS &&
                    (nested_size < 2 || read16(value + offset + nested) != 0))) return false;
                nested += nested_size;
            }
            got_address = true;
        } else if (code == OPT_STATUS && (size < 2 || read16(value + offset) != 0)) return false;
        offset += size;
    }
    offer->has_address = got_address;
    return true;
}
static bool parse_domain_list(const uint8_t *value, size_t length,
                              struct aether_dhcp6_config *config) {
    size_t offset = 0;
    while (offset < length) {
        char name[AETHER_DHCP6_NAME_MAX + 1];
        size_t used = 0;
        bool first = true;
        while (offset < length && value[offset]) {
            uint8_t label = value[offset++];
            if (label > 63 || label > length - offset || used + label + (first ? 0 : 1) > AETHER_DHCP6_NAME_MAX)
                return false;
            if (!first) name[used++] = '.';
            for (unsigned i = 0; i < label; ++i) {
                uint8_t ch = value[offset++];
                if (ch < 0x21 || ch > 0x7e || ch == '.') return false;
                name[used++] = (char)ch;
            }
            first = false;
        }
        if (offset >= length || first) return false;
        ++offset; name[used] = 0;
        if (config->search_count < AETHER_DHCP6_SEARCH_MAX) {
            unsigned slot = config->search_count++;
            for (size_t i = 0; i <= used; ++i) config->search[slot][i] = name[i];
            config->search_length[slot] = (uint8_t)used;
        }
    }
    return true;
}
static bool parse_common(const uint8_t *message, size_t length, uint8_t expected_type,
    uint32_t xid, const uint8_t mac[6], uint32_t iaid, const uint8_t *expected_server,
    size_t expected_server_length, bool require_address, bool require_ia,
    struct aether_dhcp6_config *config) {
    if (!message || !mac || !config || length < 4 || message[0] != expected_type || !xid_valid(xid) ||
        message[1] != (uint8_t)(xid >> 16) || message[2] != (uint8_t)(xid >> 8) ||
        message[3] != (uint8_t)xid || (expected_server_length &&
        (!expected_server || expected_server_length > AETHER_DHCP6_DUID_MAX))) return false;
    struct aether_dhcp6_config parsed = {0};
    bool got_client = false, got_server = false, got_ia = false;
    for (size_t offset = 4; offset < length;) {
        if (length - offset < 4) return false;
        uint16_t code = read16(message + offset), size = read16(message + offset + 2);
        offset += 4;
        if (size > length - offset) return false;
        const uint8_t *value = message + offset;
        if (code == OPT_CLIENT_ID) {
            if (got_client || !match_client(value, size, mac)) return false;
            got_client = true;
        } else if (code == OPT_SERVER_ID) {
            if (got_server || !size || size > AETHER_DHCP6_DUID_MAX ||
                (expected_server_length && (size != expected_server_length ||
                 !equal(value, expected_server, size)))) return false;
            for (unsigned i = 0; i < size; ++i) parsed.offer.server_id[i] = value[i];
            parsed.offer.server_id_length = (uint8_t)size;
            got_server = true;
        } else if (code == OPT_IA_NA) {
            if (got_ia || !parse_ia(value, size, iaid, &parsed.offer)) return false;
            got_ia = true;
        } else if (code == OPT_DNS_SERVERS) {
            if (size % 16) return false;
            for (size_t i = 0; i < size; i += 16) {
                if (!valid_unicast(value + i)) continue;
                bool duplicate = false;
                for (unsigned n = 0; n < parsed.dns_count; ++n)
                    if (equal(parsed.dns[n], value + i, 16)) duplicate = true;
                if (!duplicate && parsed.dns_count < AETHER_DHCP6_DNS_MAX) {
                    unsigned n = parsed.dns_count++;
                    for (unsigned j = 0; j < 16; ++j) parsed.dns[n][j] = value[i + j];
                }
            }
        } else if (code == OPT_DOMAIN_LIST && !parse_domain_list(value, size, &parsed)) return false;
        else if (code == OPT_STATUS && (size < 2 || read16(value) != 0)) return false;
        offset += size;
    }
    if (!got_client || !got_server || (require_ia && !got_ia) ||
        (require_address && !parsed.offer.has_address)) return false;
    *config = parsed;
    return true;
}
bool aether_dhcp6_parse_advertise(const uint8_t *message, size_t length,
    uint32_t transaction_id, const uint8_t mac[6], uint32_t iaid,
    struct aether_dhcp6_offer *offer) {
    if (!offer) return false;
    struct aether_dhcp6_config parsed;
    if (!parse_common(message, length, DHCP6_ADVERTISE, transaction_id, mac, iaid,
                      0, 0, true, true, &parsed)) return false;
    *offer = parsed.offer;
    return true;
}
bool aether_dhcp6_parse_reply(const uint8_t *message, size_t length,
    uint32_t transaction_id, const uint8_t mac[6], uint32_t iaid,
    const uint8_t *server_id, size_t server_id_length, bool require_address,
    struct aether_dhcp6_config *config) {
    return parse_common(message, length, DHCP6_REPLY, transaction_id, mac, iaid,
                        server_id, server_id_length, require_address, require_address, config);
}

void aether_dhcp6_client_start(struct aether_dhcp6_client *client, const uint8_t mac[6],
    uint32_t iaid, uint32_t xid, bool managed, bool other, uint64_t now) {
    if (!client) return;
    *client = (struct aether_dhcp6_client){.phase = AETHER_DHCP6_IDLE, .iaid = iaid,
                                           .transaction_id = xid, .managed = managed,
                                           .other = other};
    if (!mac || !xid_valid(xid) || (!managed && !other)) return;
    client->phase = managed ? AETHER_DHCP6_SOLICITING : AETHER_DHCP6_INFORMATION;
    client->exchange_started = now;
    client->next_transmission = now;
    client->retransmission_ticks = 100;
}

static uint32_t new_transaction_id(uint32_t old, uint16_t sample) {
    uint32_t xid = (old + 0x010001u + sample) & 0x00ffffffu;
    return xid == old ? (old + 1u) & 0x00ffffffu : xid;
}
static void begin_exchange(struct aether_dhcp6_client *client, uint64_t now, uint32_t initial_rt,
                           uint16_t random_sample) {
    client->transaction_id = new_transaction_id(client->transaction_id, random_sample);
    client->exchange_started = now;
    client->next_transmission = now;
    client->retransmission_ticks = initial_rt;
    client->transmissions = 0;
}
static void set_lease_times(struct aether_dhcp6_client *client, uint64_t now) {
    uint32_t valid = client->offer.valid_seconds;
    uint32_t t1 = client->offer.t1_seconds, t2 = client->offer.t2_seconds;
    if (!t1 && !t2) {
        t1 = valid / 2u;
        t2 = (uint32_t)(((uint64_t)valid * 4u) / 5u);
    } else if (!t1) t1 = t2 / 2u;
    else if (!t2) t2 = t1 + (valid - (t1 < valid ? t1 : valid)) / 2u;
    if (t1 > valid) t1 = valid;
    if (t2 > valid) t2 = valid;
    if (t1 && t2 && t1 >= t2) t1 = t2 > 1 ? t2 - 1 : 0;
    client->lease_expires = now + (uint64_t)valid * AETHER_DHCP6_TICKS_PER_SECOND;
    client->renew_at = t1 ? now + (uint64_t)t1 * AETHER_DHCP6_TICKS_PER_SECOND : client->lease_expires;
    client->rebind_at = t2 ? now + (uint64_t)t2 * AETHER_DHCP6_TICKS_PER_SECOND : client->lease_expires;
}

size_t aether_dhcp6_client_tick(struct aether_dhcp6_client *client, const uint8_t mac[6],
    uint64_t now, uint16_t sample, uint8_t *message, size_t capacity) {
    if (!client || !mac || !message) return 0;
    if ((client->phase == AETHER_DHCP6_BOUND || client->phase == AETHER_DHCP6_RENEWING ||
         client->phase == AETHER_DHCP6_REBINDING) && now >= client->lease_expires) {
        client->phase = client->managed ? AETHER_DHCP6_SOLICITING : AETHER_DHCP6_INFORMATION;
        client->config = (struct aether_dhcp6_config){0};
        client->offer = (struct aether_dhcp6_offer){0};
        begin_exchange(client, now, 100, sample);
    } else if (client->phase == AETHER_DHCP6_BOUND) {
        if (now >= client->rebind_at) {
            client->phase = AETHER_DHCP6_REBINDING;
            begin_exchange(client, now, 1000, sample);
        } else if (now >= client->renew_at) {
            client->phase = AETHER_DHCP6_RENEWING;
            begin_exchange(client, now, 1000, sample);
        }
    } else if (client->phase == AETHER_DHCP6_RENEWING && now >= client->rebind_at) {
        client->phase = AETHER_DHCP6_REBINDING;
        begin_exchange(client, now, 1000, sample);
    }
    if (!client || !mac || !message || now < client->next_transmission) return 0;
    uint64_t elapsed = now - client->exchange_started;
    uint16_t elapsed_hundredths = elapsed > UINT16_MAX ? UINT16_MAX : (uint16_t)elapsed;
    size_t length = 0;
    if (client->phase == AETHER_DHCP6_SOLICITING)
        length = aether_dhcp6_solicit(mac, client->transaction_id, client->iaid,
                                      elapsed_hundredths, message, capacity);
    else if (client->phase == AETHER_DHCP6_REQUESTING)
        length = aether_dhcp6_request(mac, client->transaction_id, client->iaid,
                                      elapsed_hundredths, &client->offer, message, capacity);
    else if (client->phase == AETHER_DHCP6_RENEWING)
        length = aether_dhcp6_renew(mac, client->transaction_id, client->iaid,
                                    elapsed_hundredths, &client->offer, message, capacity);
    else if (client->phase == AETHER_DHCP6_REBINDING)
        length = aether_dhcp6_rebind(mac, client->transaction_id, client->iaid,
                                     elapsed_hundredths, &client->offer, message, capacity);
    else if (client->phase == AETHER_DHCP6_INFORMATION)
        length = aether_dhcp6_information_request(mac, client->transaction_id,
                                                   elapsed_hundredths, message, capacity);
    else return 0;
    if (!length) return 0;
    uint32_t base = client->retransmission_ticks ? client->retransmission_ticks : 100;
    /* RFC 9915 uses RT = 2*IRT + RAND*RT; sample supplies RAND in [-0.1, 0.1]. */
    int32_t jitter = (int32_t)(sample % 2001u) - 1000;
    uint64_t interval = client->transmissions ? (uint64_t)base * 2u : base;
    uint64_t jitter_base = client->transmissions ? base : interval;
    int64_t adjusted = (int64_t)interval + (int64_t)jitter_base * jitter / 10000;
    if (adjusted < 1) adjusted = 1;
    client->next_transmission = now + (uint64_t)adjusted;
    uint32_t maximum = client->phase == AETHER_DHCP6_SOLICITING ? 360000u :
                       client->phase == AETHER_DHCP6_INFORMATION ? 360000u :
                       (client->phase == AETHER_DHCP6_RENEWING ||
                        client->phase == AETHER_DHCP6_REBINDING) ? 60000u : 3000u;
    client->retransmission_ticks = (uint64_t)adjusted > maximum ? maximum : (uint32_t)adjusted;
    ++client->transmissions;
    return length;
}

bool aether_dhcp6_client_receive(struct aether_dhcp6_client *client, const uint8_t mac[6],
    const uint8_t *message, size_t length, uint32_t next_xid, uint64_t now) {
    if (!client || !mac || !message || !xid_valid(next_xid)) return false;
    if (client->phase == AETHER_DHCP6_SOLICITING) {
        struct aether_dhcp6_offer offer;
        if (!aether_dhcp6_parse_advertise(message, length, client->transaction_id,
                                          mac, client->iaid, &offer)) return false;
        client->offer = offer;
        client->transaction_id = next_xid;
        client->phase = AETHER_DHCP6_REQUESTING;
        client->exchange_started = now;
        client->next_transmission = now;
        client->retransmission_ticks = 100;
        client->transmissions = 0;
        return true;
    }
    if (client->phase == AETHER_DHCP6_REQUESTING) {
        struct aether_dhcp6_config config;
        if (!aether_dhcp6_parse_reply(message, length, client->transaction_id, mac,
            client->iaid, client->offer.server_id, client->offer.server_id_length,
            true, &config)) return false;
        client->config = config;
        client->offer = config.offer;
        client->phase = AETHER_DHCP6_BOUND;
        set_lease_times(client, now);
        client->transmissions = 0;
        if (++client->config_generation == 0) ++client->config_generation;
        return true;
    }
    if (client->phase == AETHER_DHCP6_RENEWING || client->phase == AETHER_DHCP6_REBINDING) {
        struct aether_dhcp6_config config;
        const uint8_t *server = client->phase == AETHER_DHCP6_RENEWING
            ? client->offer.server_id : 0;
        size_t server_length = client->phase == AETHER_DHCP6_RENEWING
            ? client->offer.server_id_length : 0;
        if (!aether_dhcp6_parse_reply(message, length, client->transaction_id, mac,
            client->iaid, server, server_length, true, &config)) return false;
        client->config = config;
        client->offer = config.offer;
        client->phase = AETHER_DHCP6_BOUND;
        set_lease_times(client, now);
        client->transmissions = 0;
        if (++client->config_generation == 0) ++client->config_generation;
        return true;
    }
    if (client->phase == AETHER_DHCP6_INFORMATION) {
        struct aether_dhcp6_config config;
        if (!aether_dhcp6_parse_reply(message, length, client->transaction_id, mac,
            client->iaid, 0, 0, false, &config)) return false;
        client->config = config;
        client->phase = AETHER_DHCP6_INFORMED;
        if (++client->config_generation == 0) ++client->config_generation;
        return true;
    }
    return false;
}
