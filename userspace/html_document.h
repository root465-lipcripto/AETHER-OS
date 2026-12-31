#ifndef AETHER_HTML_DOCUMENT_H
#define AETHER_HTML_DOCUMENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_HTML_SOURCE_MAX 32768u
#define AETHER_HTML_NODES_MAX 1024u
#define AETHER_HTML_POOL_MAX 65536u
#define AETHER_HTML_RULES_MAX 64u
#define AETHER_HTML_DEPTH_MAX 64u
#define AETHER_HTML_GLYPHS_MAX 8192u

enum aether_html_tag {
    AETHER_HTML_UNKNOWN, AETHER_HTML_TEXT, AETHER_HTML_HTML, AETHER_HTML_HEAD,
    AETHER_HTML_BODY, AETHER_HTML_TITLE, AETHER_HTML_STYLE, AETHER_HTML_SCRIPT,
    AETHER_HTML_P, AETHER_HTML_DIV, AETHER_HTML_SPAN, AETHER_HTML_H1,
    AETHER_HTML_H2, AETHER_HTML_H3, AETHER_HTML_A, AETHER_HTML_BR,
    AETHER_HTML_HR, AETHER_HTML_UL, AETHER_HTML_OL, AETHER_HTML_LI,
    AETHER_HTML_PRE, AETHER_HTML_B, AETHER_HTML_STRONG, AETHER_HTML_I,
    AETHER_HTML_EM, AETHER_HTML_META, AETHER_HTML_LINK, AETHER_HTML_IMG,
    AETHER_HTML_FORM, AETHER_HTML_INPUT, AETHER_HTML_BUTTON,
    AETHER_HTML_SELECT, AETHER_HTML_OPTION, AETHER_HTML_LABEL, AETHER_HTML_TEXTAREA
};

struct aether_html_slice { uint32_t offset, length; };
struct aether_html_node {
    struct aether_html_slice text, href, style, class_name, id, label_for;
    struct aether_html_slice name, value, action, method, type;
    uint8_t form_flags;
    int32_t list_number;
    bool list_number_present;
    bool list_reversed;
    uint16_t parent, first, last, next;
    uint8_t tag;
};
#define AETHER_HTML_STYLE_COLOR 1u
#define AETHER_HTML_STYLE_WEIGHT 2u
#define AETHER_HTML_STYLE_SIZE 4u
#define AETHER_HTML_STYLE_DISPLAY 8u
#define AETHER_HTML_STYLE_SPACE 16u
#define AETHER_HTML_STYLE_DECORATION 32u
#define AETHER_HTML_STYLE_ITALIC 64u
enum aether_html_display { AETHER_HTML_INLINE, AETHER_HTML_BLOCK, AETHER_HTML_NONE };
struct aether_html_style {
    uint32_t color;
    uint8_t set, bold, scale, display, pre, underline, italic;
};
struct aether_html_rule {
    char selector[48];
    uint8_t specificity;
    struct aether_html_style style;
};
struct aether_html_document {
    struct aether_html_node nodes[AETHER_HTML_NODES_MAX];
    char pool[AETHER_HTML_POOL_MAX];
    struct aether_html_rule rules[AETHER_HTML_RULES_MAX];
    uint32_t node_count, pool_size, rule_count;
    uint16_t title;
};
#define AETHER_HTML_ATTR_DISABLED 1u
#define AETHER_HTML_ATTR_CHECKED 2u
#define AETHER_HTML_ATTR_REQUIRED 4u
#define AETHER_HTML_ATTR_VALUE_PRESENT 8u
#define AETHER_HTML_ATTR_SELECTED 16u
#define AETHER_HTML_ATTR_MULTIPLE 32u
struct aether_html_glyph {
    uint32_t codepoint;
    uint16_t x, y, link, control;
    uint8_t scale, flags;
    uint32_t color;
};
#define AETHER_HTML_GLYPH_BOLD 1u
#define AETHER_HTML_GLYPH_UNDERLINE 2u
#define AETHER_HTML_GLYPH_ITALIC 4u
struct aether_html_layout {
    struct aether_html_glyph glyphs[AETHER_HTML_GLYPHS_MAX];
    uint16_t node_y[AETHER_HTML_NODES_MAX];
    uint32_t count, height;
};
enum aether_html_result { AETHER_HTML_OK, AETHER_HTML_LIMIT, AETHER_HTML_INVALID };
/* Node zero is the document root and zero also denotes an absent link. */
enum aether_html_result aether_html_parse(struct aether_html_document *doc,
                                         const uint8_t *source, size_t length);
enum aether_html_result aether_html_layout_document(const struct aether_html_document *doc,
    uint16_t columns, struct aether_html_layout *layout);
const char *aether_html_string(const struct aether_html_document *doc, struct aether_html_slice slice);
struct aether_html_forms;
enum aether_html_result aether_html_layout_forms(const struct aether_html_document *doc,
    uint16_t columns, struct aether_html_layout *layout, const struct aether_html_forms *forms);
uint16_t aether_html_control_at(const struct aether_html_layout *layout, uint16_t x, uint32_t y);
uint16_t aether_html_link_at(const struct aether_html_layout *layout, uint16_t x, uint32_t y);
#endif
