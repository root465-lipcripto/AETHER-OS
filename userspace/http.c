#include "http.h"

enum { STATUS, HEADERS, FIXED, UNTIL_CLOSE, CHUNK_SIZE, CHUNK_DATA,
       CHUNK_CR, CHUNK_LF, TRAILERS, COMPLETE, BAD, LIMIT };
static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int hex(char c) {
    if (digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool token(char c) {
    if (alpha(c) || digit(c)) return true;
    const char *extra = "!#$%&'*+-.^_`|~";
    for (size_t i = 0; extra[i]; ++i) if (c == extra[i]) return true;
    return false;
}
static bool equal_ci(const char *s, size_t n, const char *word) {
    size_t i = 0;
    for (; i < n && word[i]; ++i) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != word[i]) return false;
    }
    return i == n && !word[i];
}
static bool ows(char c) { return c == ' ' || c == '\t'; }
static bool field_char(unsigned char c) { return c == '\t' || (c >= 32 && c != 127); }
static enum aether_http_parse_result result(const struct aether_http_parser *p) {
    return p->state == COMPLETE ? AETHER_HTTP_DONE : p->state == BAD ? AETHER_HTTP_INVALID :
           p->state == LIMIT ? AETHER_HTTP_LIMIT : AETHER_HTTP_MORE;
}
static bool decimal(const char *s, size_t n, size_t *value) {
    if (!n) return false;
    size_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!digit(s[i]) || v > (SIZE_MAX - (unsigned)(s[i] - '0')) / 10) return false;
        v = v * 10 + (unsigned)(s[i] - '0');
    }
    *value = v; return true;
}
static bool content_length(struct aether_http_parser *p, const char *s, size_t n) {
    size_t i = 0;
    do {
        while (i < n && ows(s[i])) ++i;
        size_t start = i;
        while (i < n && digit(s[i])) ++i;
        size_t value;
        if (!decimal(s + start, i - start, &value) || (p->has_length && value != p->remaining)) return false;
        p->has_length = true; p->remaining = value;
        while (i < n && ows(s[i])) ++i;
        if (i == n) return true;
        if (s[i++] != ',') return false;
    } while (i < n);
    return false;
}
static bool field(struct aether_http_parser *p, bool trailer) {
    size_t n = p->line_length, colon = 0;
    while (colon < n && token(p->line[colon])) ++colon;
    if (!colon || colon == n || p->line[colon] != ':') return false;
    size_t start = colon + 1, end = n;
    while (start < end && ows(p->line[start])) ++start;
    while (end > start && ows(p->line[end - 1])) --end;
    for (size_t i = start; i < end; ++i) if (!field_char((unsigned char)p->line[i])) return false;
    bool cl = equal_ci(p->line, colon, "content-length");
    bool te = equal_ci(p->line, colon, "transfer-encoding");
    bool location = equal_ci(p->line, colon, "location");
    if (trailer && (cl || te || location)) return false;
    if (cl) return content_length(p, p->line + start, end - start);
    if (location) {
        size_t size = end - start;
        if (p->location_present || size >= sizeof(p->location)) return false;
        for (size_t i = 0; i < size; ++i) p->location[i] = p->line[start + i];
        p->location[size] = 0;
        p->location_present = true;
        return true;
    }
    if (te) {
        /* Only the chunked transfer coding is supported. */
        if (p->chunked || !equal_ci(p->line + start, end - start, "chunked")) return false;
        p->chunked = true;
    }
    return true;
}
/* Parse chunk extensions, including quoted strings and quoted pairs. */
static bool chunk_size(struct aether_http_parser *p) {
    size_t i = 0, value = 0, n = p->line_length;
    int h;
    while (i < n && (h = hex(p->line[i])) >= 0) {
        if (value > (SIZE_MAX - (unsigned)h) / 16) return false;
        value = value * 16 + (unsigned)h; ++i;
    }
    if (!i) return false;
    while (i < n) {
        while (i < n && ows(p->line[i])) ++i;
        if (i == n || p->line[i++] != ';') return false;
        while (i < n && ows(p->line[i])) ++i;
        size_t start = i;
        while (i < n && token(p->line[i])) ++i;
        if (i == start) return false;
        while (i < n && ows(p->line[i])) ++i;
        if (i < n && p->line[i] == '=') {
            ++i;
            while (i < n && ows(p->line[i])) ++i;
            if (i < n && p->line[i] == '"') {
                ++i;
                while (i < n && p->line[i] != '"') {
                    if (p->line[i] == '\\') { if (++i == n) return false; }
                    if (!field_char((unsigned char)p->line[i])) return false;
                    ++i;
                }
                if (i == n) return false;
                ++i;
            } else {
                start = i;
                while (i < n && token(p->line[i])) ++i;
                if (i == start) return false;
            }
        }
    }
    if (value > p->capacity - p->length) { p->state = LIMIT; return true; }
    p->remaining = value;
    p->state = value ? CHUNK_DATA : TRAILERS;
    return true;
}
static bool line_done(struct aether_http_parser *p) {
    size_t n = p->line_length;
    if (p->state == STATUS) {
        if (n < 12 || p->line[0] != 'H' || p->line[1] != 'T' || p->line[2] != 'T' ||
            p->line[3] != 'P' || p->line[4] != '/' || p->line[5] != '1' ||
            p->line[6] != '.' || (p->line[7] != '0' && p->line[7] != '1') ||
            p->line[8] != ' ' || !digit(p->line[9]) || !digit(p->line[10]) ||
            !digit(p->line[11]) || (n > 12 && p->line[12] != ' ')) return false;
        for (size_t i = 13; i < n; ++i) if (!field_char((unsigned char)p->line[i])) return false;
        p->status = (unsigned)(p->line[9] - '0') * 100 + (unsigned)(p->line[10] - '0') * 10 +
                    (unsigned)(p->line[11] - '0');
        if (p->status < 100 || p->status > 599 || p->status == 101) return false;
        p->state = HEADERS; return true;
    }
    if (p->state == CHUNK_SIZE) return chunk_size(p);
    if (p->state == TRAILERS) {
        if (!n) { p->state = COMPLETE; return true; }
        return field(p, true);
    }
    if (p->state != HEADERS) return false;
    if (n) return field(p, false);
    if (p->has_length && p->chunked) return false;
    if (p->status < 200) {
        if (++p->informational > 8) return false;
        p->has_length = p->chunked = false; p->remaining = 0; p->state = STATUS;
    } else if (p->status == 204 || p->status == 304) p->state = COMPLETE;
    else if (p->chunked) p->state = CHUNK_SIZE;
    else if (p->has_length) {
        if (p->remaining > p->capacity) p->state = LIMIT;
        else p->state = p->remaining ? FIXED : COMPLETE;
    } else p->state = UNTIL_CLOSE;
    return true;
}
void aether_http_parser_init(struct aether_http_parser *p, uint8_t *body, size_t capacity) {
    *p = (struct aether_http_parser){.body = body, .capacity = capacity, .state = STATUS};
    if (!body && capacity) p->state = BAD;
}
enum aether_http_parse_result aether_http_feed(struct aether_http_parser *p,
    const uint8_t *data, size_t length, size_t *consumed) {
    size_t i = 0;
    if (!p || (!data && length)) { if (consumed) *consumed = 0; return AETHER_HTTP_INVALID; }
    while (i < length && result(p) == AETHER_HTTP_MORE) {
        uint8_t c = data[i++];
        if (p->state == FIXED || p->state == CHUNK_DATA || p->state == UNTIL_CLOSE) {
            if (p->length == p->capacity) { p->state = LIMIT; break; }
            p->body[p->length++] = c;
            if (p->state != UNTIL_CLOSE && !--p->remaining)
                p->state = p->state == FIXED ? COMPLETE : CHUNK_CR;
        } else if (p->state == CHUNK_CR || p->state == CHUNK_LF) {
            if (c != (p->state == CHUNK_CR ? '\r' : '\n')) p->state = BAD;
            else p->state = p->state == CHUNK_CR ? CHUNK_LF : CHUNK_SIZE;
        } else {
            if (p->state != CHUNK_SIZE && ++p->header_bytes > AETHER_HTTP_HEADERS_MAX) {
                p->state = LIMIT; break;
            }
            if (p->saw_cr) {
                p->saw_cr = false;
                if (c != '\n' || !line_done(p)) p->state = BAD;
                p->line_length = 0;
            } else if (c == '\r') p->saw_cr = true;
            else if (c == '\n' || !c) p->state = BAD;
            else if (p->line_length == sizeof(p->line)) p->state = LIMIT;
            else p->line[p->line_length++] = (char)c;
        }
    }
    if (consumed) *consumed = i;
    return result(p);
}
enum aether_http_parse_result aether_http_eof(struct aether_http_parser *p) {
    if (!p) return AETHER_HTTP_INVALID;
    if (p->state == UNTIL_CLOSE) p->state = COMPLETE;
    else if (result(p) == AETHER_HTTP_MORE) p->state = BAD;
    return result(p);
}
size_t aether_http_get_request(const char *authority, const char *target,
                               uint8_t *out, size_t capacity) {
    if (!authority || !target || !out || !*authority || *target != '/') return 0;
    size_t a = 0, t = 0;
    while (authority[a]) {
        char c = authority[a];
        if (a >= 255 || !(alpha(c) || digit(c) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']')) return 0;
        ++a;
    }
    while (target[t]) {
        unsigned char c = (unsigned char)target[t];
        if (t >= AETHER_HTTP_REQUEST_MAX || c < 33 || c > 126 || c == '#') return 0;
        if (c == '%' && (hex(target[t + 1]) < 0 || !target[t + 1] || hex(target[t + 2]) < 0)) return 0;
        ++t;
    }
    static const char prefix[] = "GET ", middle[] = " HTTP/1.1\r\nHost: ";
    static const char suffix[] = "\r\nConnection: close\r\nAccept: */*\r\n\r\n";
    size_t need = sizeof(prefix)-1 + t + sizeof(middle)-1 + a + sizeof(suffix)-1;
    if (need > capacity || need > AETHER_HTTP_REQUEST_MAX) return 0;
    size_t at = 0;
    for (size_t i = 0; i < sizeof(prefix)-1; ++i) out[at++] = (uint8_t)prefix[i];
    for (size_t i = 0; i < t; ++i) out[at++] = (uint8_t)target[i];
    for (size_t i = 0; i < sizeof(middle)-1; ++i) out[at++] = (uint8_t)middle[i];
    for (size_t i = 0; i < a; ++i) out[at++] = (uint8_t)authority[i];
    for (size_t i = 0; i < sizeof(suffix)-1; ++i) out[at++] = (uint8_t)suffix[i];
    return at;
}
