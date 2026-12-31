#ifndef AETHER_HTML_FORMS_H
#define AETHER_HTML_FORMS_H
#include "html_document.h"

#define AETHER_HTML_CONTROLS_MAX 32u
#define AETHER_HTML_VALUE_MAX 128u
enum aether_control_kind {
    AETHER_CONTROL_TEXT, AETHER_CONTROL_CHECKBOX, AETHER_CONTROL_SUBMIT,
    AETHER_CONTROL_HIDDEN, AETHER_CONTROL_RADIO, AETHER_CONTROL_SELECT,
    AETHER_CONTROL_TEXTAREA
};
struct aether_html_control {
    uint16_t node, form;
    uint8_t kind, flags;
    bool checked;
    uint16_t selected_option, active_option;
    unsigned length, cursor;
    char value[AETHER_HTML_VALUE_MAX];
};
struct aether_html_forms {
    struct aether_html_control controls[AETHER_HTML_CONTROLS_MAX];
    uint8_t option_selected[(AETHER_HTML_NODES_MAX+7u)/8u];
    unsigned count;
    uint16_t focused;
};
/* Controls are keyed by document node. A zero node denotes no focus. */
bool aether_html_forms_init(const struct aether_html_document *doc, struct aether_html_forms *forms);
struct aether_html_control *aether_html_control(struct aether_html_forms *forms, uint16_t node);
const struct aether_html_control *aether_html_control_const(const struct aether_html_forms *forms, uint16_t node);
uint16_t aether_html_forms_next(struct aether_html_forms *forms);
bool aether_html_forms_edit(struct aether_html_forms *forms, uint32_t key);
bool aether_html_forms_radio(const struct aether_html_document *doc,
    struct aether_html_forms *forms, uint16_t node, int direction);
bool aether_html_forms_select(const struct aether_html_document *doc,
    struct aether_html_forms *forms, uint16_t node, int direction);
bool aether_html_forms_toggle_option(const struct aether_html_document *doc,
    struct aether_html_forms *forms, uint16_t node);
/* Encodes successful controls and validates required fields. Only GET is supported. */
bool aether_html_forms_query(const struct aether_html_document *doc, const struct aether_html_forms *forms,
    uint16_t submitter, char *out, size_t capacity, uint16_t *form);
#endif
