#include "html_document.h"

bool aether_html_parse_styles(struct aether_html_document *doc);

static bool space(unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
static unsigned char lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 32) : c; }
static bool namechar(unsigned char c) {
    c = lower(c);
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}
static bool equal(const uint8_t *s, size_t n, const char *word) {
    size_t i = 0;
    while (i < n && word[i] && lower(s[i]) == (unsigned char)word[i]) ++i;
    return i == n && !word[i];
}
static bool starts(const uint8_t *s, size_t n, const char *word) {
    size_t i = 0;
    while (word[i] && i < n && lower(s[i]) == (unsigned char)word[i]) ++i;
    return !word[i];
}
static void clear_bytes(void *p, size_t n) {
    unsigned char *b = p;
    while (n--) *b++ = 0;
}
static enum aether_html_tag tag_name(const uint8_t *s, size_t n) {
    static const struct { const char *name; enum aether_html_tag tag; } tags[] = {
        {"html",AETHER_HTML_HTML},{"head",AETHER_HTML_HEAD},{"body",AETHER_HTML_BODY},
        {"title",AETHER_HTML_TITLE},{"style",AETHER_HTML_STYLE},{"script",AETHER_HTML_SCRIPT},
        {"p",AETHER_HTML_P},{"div",AETHER_HTML_DIV},{"span",AETHER_HTML_SPAN},
        {"h1",AETHER_HTML_H1},{"h2",AETHER_HTML_H2},{"h3",AETHER_HTML_H3},
        {"a",AETHER_HTML_A},{"br",AETHER_HTML_BR},{"hr",AETHER_HTML_HR},
        {"ul",AETHER_HTML_UL},{"ol",AETHER_HTML_OL},{"li",AETHER_HTML_LI},
        {"pre",AETHER_HTML_PRE},{"b",AETHER_HTML_B},{"strong",AETHER_HTML_STRONG},
        {"i",AETHER_HTML_I},{"em",AETHER_HTML_EM},{"meta",AETHER_HTML_META},
        {"link",AETHER_HTML_LINK},{"img",AETHER_HTML_IMG},
        {"form",AETHER_HTML_FORM},{"input",AETHER_HTML_INPUT},{"button",AETHER_HTML_BUTTON},
        {"label",AETHER_HTML_LABEL},
        {"select",AETHER_HTML_SELECT},{"option",AETHER_HTML_OPTION},
        {"textarea",AETHER_HTML_TEXTAREA}
    };
    for (size_t i = 0; i < sizeof(tags)/sizeof(tags[0]); ++i)
        if (equal(s, n, tags[i].name)) return tags[i].tag;
    return AETHER_HTML_UNKNOWN;
}
static bool void_tag(unsigned tag) {
    return tag == AETHER_HTML_BR || tag == AETHER_HTML_HR || tag == AETHER_HTML_META ||
           tag == AETHER_HTML_LINK || tag == AETHER_HTML_IMG || tag == AETHER_HTML_INPUT;
}
static size_t utf8(uint32_t cp, char out[4]) {
    if (!cp || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0]=(char)(0xc0 | cp>>6); out[1]=(char)(0x80 | (cp&63)); return 2; }
    if (cp < 0x10000) {
        out[0]=(char)(0xe0 | cp>>12); out[1]=(char)(0x80 | ((cp>>6)&63));
        out[2]=(char)(0x80 | (cp&63)); return 3;
    }
    out[0]=(char)(0xf0 | cp>>18); out[1]=(char)(0x80 | ((cp>>12)&63));
    out[2]=(char)(0x80 | ((cp>>6)&63)); out[3]=(char)(0x80 | (cp&63)); return 4;
}
/* Decode only complete, semicolon-terminated references. Unknown names remain literal. */
static size_t reference(const uint8_t *s, size_t n, uint32_t *cp) {
    static const struct { const char *name; uint32_t cp; } names[] = {
        {"amp",38},{"lt",60},{"gt",62},{"quot",34},{"apos",39},{"nbsp",160}
    };
    size_t end = 1;
    while (end < n && end <= 12 && s[end] != ';' && !space(s[end]) && s[end] != '&') ++end;
    if (end >= n || s[end] != ';' || end < 2) return 0;
    if (s[1] == '#') {
        size_t i = 2; unsigned base = 10;
        if (i < end && lower(s[i]) == 'x') { base = 16; ++i; }
        if (i == end) return 0;
        uint32_t value = 0;
        for (; i < end; ++i) {
            unsigned char c = lower(s[i]);
            unsigned digit = c >= '0' && c <= '9' ? (unsigned)(c-'0') :
                             c >= 'a' && c <= 'f' ? (unsigned)(c-'a')+10u : 32u;
            if (digit >= base || value > (0x10ffffu-digit)/base) return 0;
            value = value*base + digit;
        }
        *cp = value; return end+1;
    }
    for (size_t i = 0; i < sizeof(names)/sizeof(names[0]); ++i)
        if (equal(s+1, end-1, names[i].name)) { *cp=names[i].cp; return end+1; }
    return 0;
}
static bool store(struct aether_html_document *d, const uint8_t *s, size_t n,
                  struct aether_html_slice *slice, bool decode) {
    if (d->pool_size >= AETHER_HTML_POOL_MAX) return false;
    slice->offset = d->pool_size;
    for (size_t i = 0; i < n;) {
        char bytes[4]; size_t count = 1, used = 0;
        bytes[0] = (char)(s[i] ? s[i] : '?');
        if (decode && s[i] == '&') {
            uint32_t cp;
            used = reference(s+i, n-i, &cp);
            if (used) count = utf8(cp, bytes);
        }
        if (!used) used = 1;
        if (count >= AETHER_HTML_POOL_MAX - d->pool_size) return false;
        for (size_t j=0; j<count; ++j) d->pool[d->pool_size++] = bytes[j];
        i += used;
    }
    slice->length = d->pool_size - slice->offset;
    d->pool[d->pool_size++] = 0;
    return true;
}
const char *aether_html_string(const struct aether_html_document *d, struct aether_html_slice s) {
    if (!d || !s.length || s.offset >= d->pool_size || s.length >= d->pool_size-s.offset) return "";
    return d->pool+s.offset;
}
static bool add_node(struct aether_html_document *d, uint16_t parent, unsigned tag, uint16_t *out) {
    if (d->node_count >= AETHER_HTML_NODES_MAX) return false;
    uint16_t id = (uint16_t)d->node_count++;
    struct aether_html_node *node = &d->nodes[id];
    clear_bytes(node, sizeof(*node));
    node->tag = (uint8_t)tag; node->parent = parent;
    struct aether_html_node *p = &d->nodes[parent];
    if (p->last) d->nodes[p->last].next = id; else p->first = id;
    p->last = id; *out = id; return true;
}
static bool text_node(struct aether_html_document *d, uint16_t parent,
                      const uint8_t *s, size_t n, bool decode) {
    uint16_t id;
    return !n || (add_node(d,parent,AETHER_HTML_TEXT,&id) &&
                   store(d,s,n,&d->nodes[id].text,decode));
}
static void skip_space(const uint8_t *s, size_t n, size_t *i) {
    while (*i < n && space(s[*i])) ++*i;
}
static size_t scan_tag_end(const uint8_t *s, size_t n, size_t i) {
    uint8_t quote = 0;
    for (; i < n; ++i) {
        if (quote) { if (s[i] == quote) quote = 0; }
        else if (s[i] == '\'' || s[i] == '"') quote = s[i];
        else if (s[i] == '>') return i+1;
    }
    return n;
}
static bool attributes(struct aether_html_document *d, struct aether_html_node *node,
                       const uint8_t *s, size_t end, size_t i) {
    while (i < end) {
        skip_space(s,end,&i);
        if (i >= end || s[i] == '>' || s[i] == '/') break;
        size_t start = i;
        while (i < end && namechar(s[i])) ++i;
        if (i == start) { ++i; continue; }
        size_t name_len = i-start;
        skip_space(s,end,&i);
        size_t value = i, length = 0;
        if (i < end && s[i] == '=') {
            ++i; skip_space(s,end,&i);
            if (i < end && (s[i] == '\'' || s[i] == '"')) {
                uint8_t q = s[i++]; value = i;
                while (i < end && s[i] != q) ++i;
                length = i-value; if (i < end) ++i;
            } else {
                value = i;
                while (i < end && !space(s[i]) && s[i] != '>') ++i;
                length = i-value;
            }
        }
        struct aether_html_slice *dest = 0;
        if (equal(s+start,name_len,"href")) dest=&node->href;
        else if (equal(s+start,name_len,"style")) dest=&node->style;
        else if (equal(s+start,name_len,"class")) dest=&node->class_name;
        else if (equal(s+start,name_len,"id")) dest=&node->id;
        else if (equal(s+start,name_len,"for") && node->tag==AETHER_HTML_LABEL)
            dest=&node->label_for;
        else if (equal(s+start,name_len,"name")) dest=&node->name;
        else if (equal(s+start,name_len,"value")) {
            dest=&node->value; node->form_flags |= AETHER_HTML_ATTR_VALUE_PRESENT;
            if (node->tag == AETHER_HTML_LI && length) {
                bool valid = true;
                size_t at = value;
                bool negative = at < value + length && s[at] == '-';
                if (negative) ++at;
                uint32_t number = 0;
                for (; valid && at < value + length; ++at) {
                    if (s[at] < '0' || s[at] > '9') { valid = false; break; }
                    unsigned digit = (unsigned)(s[at] - '0');
                    if (number > (999999999u - digit) / 10u) { valid = false; break; }
                    number = number * 10u + digit;
                }
                if (valid && at > value) {
                    node->list_number = negative ? -(int32_t)number : (int32_t)number;
                    node->list_number_present = true;
                }
            }
        }
        else if (equal(s+start,name_len,"action")) dest=&node->action;
        else if (equal(s+start,name_len,"method")) dest=&node->method;
        else if (equal(s+start,name_len,"type")) dest=&node->type;
        else if (equal(s+start,name_len,"disabled")) node->form_flags |= AETHER_HTML_ATTR_DISABLED;
        else if (equal(s+start,name_len,"checked")) node->form_flags |= AETHER_HTML_ATTR_CHECKED;
        else if (equal(s+start,name_len,"required")) node->form_flags |= AETHER_HTML_ATTR_REQUIRED;
        else if (equal(s+start,name_len,"selected")) node->form_flags |= AETHER_HTML_ATTR_SELECTED;
        else if (equal(s+start,name_len,"multiple")) node->form_flags |= AETHER_HTML_ATTR_MULTIPLE;
        else if (equal(s+start,name_len,"reversed") && node->tag == AETHER_HTML_OL)
            node->list_reversed = true;
        else if (equal(s+start,name_len,"start") && node->tag == AETHER_HTML_OL) {
            bool valid = length != 0;
            size_t at = value;
            bool negative = at < value + length && s[at] == '-';
            if (negative) ++at;
            uint32_t number = 0;
            for (; valid && at < value + length; ++at) {
                if (s[at] < '0' || s[at] > '9') { valid = false; break; }
                unsigned digit = (unsigned)(s[at] - '0');
                if (number > (999999999u - digit) / 10u) { valid = false; break; }
                number = number * 10u + digit;
            }
            if (valid && at > value) {
                node->list_number = negative ? -(int32_t)number : (int32_t)number;
                node->list_number_present = true;
            }
        }
        if (dest && !dest->length && length && !store(d,s+value,length,dest,true)) return false;
    }
    return true;
}

/* A bounded HTML subset. Unknown elements retain their children. */
enum aether_html_result aether_html_parse(struct aether_html_document *d,
                                         const uint8_t *s, size_t n) {
    if (!d || (!s && n)) return AETHER_HTML_INVALID;
    if (n > AETHER_HTML_SOURCE_MAX) return AETHER_HTML_LIMIT;
    clear_bytes(d, sizeof(*d)); d->node_count = 1;
    uint16_t current = 0; unsigned depth = 0;
    for (size_t i=0; i<n;) {
        if (current && d->nodes[current].tag==AETHER_HTML_TEXTAREA) {
            size_t close=i;
            while (close+10u<=n &&
                   !(starts(s+close,n-close,"</textarea") &&
                     close+10u<n && (space(s[close+10u]) || s[close+10u]=='>'))) ++close;
            if (close>i) {
                if (!text_node(d,current,s+i,close-i,true)) return AETHER_HTML_LIMIT;
                i=close;
                continue;
            }
        }
        if (s[i] != '<') {
            size_t start=i; while (i<n && s[i]!='<') ++i;
            if (!text_node(d,current,s+start,i-start,true)) return AETHER_HTML_LIMIT;
            continue;
        }
        if (starts(s+i,n-i,"<!--")) {
            i+=4; while (i<n && !starts(s+i,n-i,"-->")) ++i;
            i = i<n ? i+3 : n; continue;
        }
        if (i+1<n && (s[i+1]=='!' || s[i+1]=='?')) { i=scan_tag_end(s,n,i+2); continue; }
        bool closing = i+1<n && s[i+1]=='/';
        size_t start=i+(closing?2u:1u), end=start;
        while (end<n && namechar(s[end])) ++end;
        if (end==start || lower(s[start])<'a' || lower(s[start])>'z') {
            if (!text_node(d,current,s+i,1,true)) return AETHER_HTML_LIMIT;
            ++i; continue;
        }
        size_t after = scan_tag_end(s,n,end);
        if (after == n && (n == 0 || s[n-1] != '>')) break;
        unsigned tag = tag_name(s+start,end-start);
        if (closing) {
            uint16_t p=current; unsigned back=0;
            while (p) {
                bool match = d->nodes[p].tag == tag;
                if (match && tag == AETHER_HTML_UNKNOWN) {
                    struct aether_html_slice name = d->nodes[p].text;
                    const char *saved = aether_html_string(d, name);
                    match = name.length == end-start;
                    for (size_t j=0; match && j<name.length; ++j)
                        if (lower((uint8_t)saved[j]) != lower(s[start+j])) match=false;
                }
                if (match) break;
                p=d->nodes[p].parent; ++back;
            }
            if (p) { current=d->nodes[p].parent; depth -= back+1; }
            i=after; continue;
        }
        if ((tag == AETHER_HTML_BODY && d->nodes[current].tag == AETHER_HTML_HEAD) ||
            (tag == AETHER_HTML_P && d->nodes[current].tag == AETHER_HTML_P) ||
            (tag == AETHER_HTML_LI && d->nodes[current].tag == AETHER_HTML_LI) ||
            (tag == AETHER_HTML_OPTION && d->nodes[current].tag == AETHER_HTML_OPTION)) {
            current=d->nodes[current].parent; --depth;
        }
        if (depth >= AETHER_HTML_DEPTH_MAX) return AETHER_HTML_LIMIT;
        uint16_t id;
        if (!add_node(d,current,tag,&id) || !attributes(d,&d->nodes[id],s,after,end))
            return AETHER_HTML_LIMIT;
        if (tag == AETHER_HTML_UNKNOWN && !store(d,s+start,end-start,&d->nodes[id].text,false))
            return AETHER_HTML_LIMIT;
        if (tag == AETHER_HTML_TITLE && !d->title) d->title=id;
        bool self_close = after >= 2 && s[after-2] == '/';
        i=after;
        if (void_tag(tag) || self_close) continue;
        if (tag == AETHER_HTML_SCRIPT || tag == AETHER_HTML_STYLE) {
            size_t raw=i;
            const char *close = tag == AETHER_HTML_SCRIPT ? "</script" : "</style";
            size_t close_length = tag == AETHER_HTML_SCRIPT ? 8u : 7u;
            while (i<n) {
                if (starts(s+i,n-i,close) && i+close_length<n &&
                    (space(s[i+close_length]) || s[i+close_length]=='>' ||
                     s[i+close_length]=='/')) break;
                ++i;
            }
            if (tag == AETHER_HTML_STYLE && !text_node(d,id,s+raw,i-raw,false))
                return AETHER_HTML_LIMIT;
            i = i<n ? scan_tag_end(s,n,i+2) : n;
            continue;
        }
        current=id; ++depth;
    }
    if (!aether_html_parse_styles(d)) return AETHER_HTML_LIMIT;
    return AETHER_HTML_OK;
}
