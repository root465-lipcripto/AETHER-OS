#include "html_forms.h"
#include "include/input_keys.h"

static char lower(char c) { return c>='A' && c<='Z' ? (char)(c+32) : c; }
static bool equal(const char *s, const char *word) {
    unsigned i=0; while (s[i] && word[i] && lower(s[i])==word[i]) ++i;
    return !s[i] && !word[i];
}
static unsigned length(const char *s) { unsigned n=0; while (s[n]) ++n; return n; }
static bool same_name(const char *a, const char *b) {
    unsigned i=0;
    while (a[i] && b[i] && a[i]==b[i]) ++i;
    return !a[i] && !b[i] && i;
}
static bool same_group(const struct aether_html_document *d,
    const struct aether_html_control *a, const struct aether_html_control *b) {
    return a->kind==AETHER_CONTROL_RADIO && b->kind==AETHER_CONTROL_RADIO &&
        a->form==b->form &&
        same_name(aether_html_string(d,d->nodes[a->node].name),
                  aether_html_string(d,d->nodes[b->node].name));
}
static void select_radio(const struct aether_html_document *d, struct aether_html_forms *f,
    struct aether_html_control *selected) {
    for (unsigned i=0; i<f->count; ++i)
        if (same_group(d,selected,&f->controls[i])) f->controls[i].checked=false;
    selected->checked=true;
}
const struct aether_html_control *aether_html_control_const(const struct aether_html_forms *f, uint16_t node) {
    if (!f || !node) return 0;
    for (unsigned i=0; i<f->count; ++i) if (f->controls[i].node==node) return &f->controls[i];
    return 0;
}
struct aether_html_control *aether_html_control(struct aether_html_forms *f, uint16_t node) {
    return (struct aether_html_control *)(void *)aether_html_control_const(f,node);
}
bool aether_html_forms_init(const struct aether_html_document *d, struct aether_html_forms *f) {
    if (!d || !f) return false;
    f->count=0; f->focused=0;
    for (uint16_t i=1; i<d->node_count; ++i) {
        const struct aether_html_node *n=&d->nodes[i];
        if (n->tag!=AETHER_HTML_INPUT && n->tag!=AETHER_HTML_BUTTON) continue;
        const char *type=aether_html_string(d,n->type);
        enum aether_control_kind kind;
        if (n->tag==AETHER_HTML_BUTTON) {
            if (*type && !equal(type,"submit")) continue;
            kind=AETHER_CONTROL_SUBMIT;
        } else if (!*type || equal(type,"text") || equal(type,"search")) kind=AETHER_CONTROL_TEXT;
        else if (equal(type,"checkbox")) kind=AETHER_CONTROL_CHECKBOX;
        else if (equal(type,"radio")) kind=AETHER_CONTROL_RADIO;
        else if (equal(type,"submit")) kind=AETHER_CONTROL_SUBMIT;
        else if (equal(type,"hidden")) kind=AETHER_CONTROL_HIDDEN;
        else continue;
        if (f->count==AETHER_HTML_CONTROLS_MAX) return false;
        uint16_t parent=n->parent;
        while (parent && d->nodes[parent].tag!=AETHER_HTML_FORM) parent=d->nodes[parent].parent;
        struct aether_html_control *c=&f->controls[f->count++];
        *c=(struct aether_html_control){.node=i,.form=parent,.kind=(uint8_t)kind,
            .flags=n->form_flags,.checked=(n->form_flags&AETHER_HTML_ATTR_CHECKED)!=0};
        const char *value=aether_html_string(d,n->value);
        if ((kind==AETHER_CONTROL_CHECKBOX || kind==AETHER_CONTROL_RADIO) &&
            !(n->form_flags&AETHER_HTML_ATTR_VALUE_PRESENT)) value="on";
        unsigned size=length(value);
        if (size>=AETHER_HTML_VALUE_MAX) return false;
        for (unsigned j=0; j<=size; ++j) c->value[j]=value[j];
        c->length=c->cursor=size;
        if (kind==AETHER_CONTROL_RADIO && c->checked && *aether_html_string(d,n->name))
            select_radio(d,f,c);
    }
    return true;
}
uint16_t aether_html_forms_next(struct aether_html_forms *f) {
    if (!f) return 0;
    unsigned start=0;
    for (unsigned i=0; i<f->count; ++i) if (f->controls[i].node==f->focused) { start=i+1; break; }
    for (unsigned j=0; j<f->count; ++j) {
        struct aether_html_control *c=&f->controls[(start+j)%f->count];
        if (c->kind!=AETHER_CONTROL_HIDDEN && !(c->flags&AETHER_HTML_ATTR_DISABLED))
            return f->focused=c->node;
    }
    return f->focused=0;
}
bool aether_html_forms_edit(struct aether_html_forms *f, uint32_t key) {
    struct aether_html_control *c=f ? aether_html_control(f,f->focused) : 0;
    if (!c || c->kind!=AETHER_CONTROL_TEXT || (c->flags&AETHER_HTML_ATTR_DISABLED)) return false;
    if (key==AETHER_KEY_LEFT) {
        if (c->cursor) {
            --c->cursor;
            while (c->cursor && ((uint8_t)c->value[c->cursor]&0xc0u)==0x80u) --c->cursor;
        }
    }
    else if (key==AETHER_KEY_RIGHT) {
        if (c->cursor<c->length) {
            ++c->cursor;
            while (c->cursor<c->length && ((uint8_t)c->value[c->cursor]&0xc0u)==0x80u) ++c->cursor;
        }
    }
    else if (key==AETHER_KEY_HOME) c->cursor=0;
    else if (key==AETHER_KEY_END) c->cursor=c->length;
    else if (key==AETHER_KEY_DELETE) {
        if (c->cursor<c->length) {
            unsigned end=c->cursor+1u;
            while (end<c->length && ((uint8_t)c->value[end]&0xc0u)==0x80u) ++end;
            for (unsigned i=c->cursor; i<=c->length-(end-c->cursor); ++i)
                c->value[i]=c->value[i+end-c->cursor];
            c->length-=end-c->cursor;
        }
    }
    else if (key==8 || key==127) {
        if (c->cursor) {
            unsigned end=c->cursor;
            --c->cursor;
            while (c->cursor && ((uint8_t)c->value[c->cursor]&0xc0u)==0x80u) --c->cursor;
            for (unsigned i=c->cursor; i<=c->length-(end-c->cursor); ++i)
                c->value[i]=c->value[i+end-c->cursor];
            c->length-=end-c->cursor;
        }
    } else if (key>=32 && key<=126 && c->length+1u<AETHER_HTML_VALUE_MAX) {
        for (unsigned i=c->length+1u; i>c->cursor; --i) c->value[i]=c->value[i-1];
        c->value[c->cursor++]=(char)key; ++c->length;
    } else return false;
    return true;
}
bool aether_html_forms_radio(const struct aether_html_document *d,
    struct aether_html_forms *f, uint16_t node, int direction) {
    struct aether_html_control *c=f ? aether_html_control(f,node) : 0;
    if (!d || !c || c->kind!=AETHER_CONTROL_RADIO ||
        (c->flags&AETHER_HTML_ATTR_DISABLED) || direction < -1 || direction > 1) return false;
    if (!direction) { select_radio(d,f,c); return true; }
    unsigned current=0;
    while (current<f->count && &f->controls[current]!=c) ++current;
    if (current==f->count) return false;
    for (unsigned step=1; step<f->count; ++step) {
        unsigned index=direction>0 ? (current+step)%f->count :
            (current+f->count-(step%f->count))%f->count;
        struct aether_html_control *next=&f->controls[index];
        if (same_group(d,c,next) && !(next->flags&AETHER_HTML_ATTR_DISABLED)) {
            select_radio(d,f,next);
            f->focused=next->node;
            return true;
        }
    }
    return false;
}
static bool put(char *out, size_t cap, size_t *at, char c) {
    if (*at+1u>=cap) return false;
    out[(*at)++]=c; out[*at]=0; return true;
}
static bool encode(char *out, size_t cap, size_t *at, const char *s) {
    static const char hex[]="0123456789ABCDEF";
    while (*s) {
        unsigned char c=(unsigned char)*s++;
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
            c=='*' || c=='-' || c=='.' || c=='_') {
            if (!put(out,cap,at,(char)c)) return false;
        } else if (c==' ') { if (!put(out,cap,at,'+')) return false; }
        else if (!put(out,cap,at,'%') || !put(out,cap,at,hex[c>>4]) || !put(out,cap,at,hex[c&15u])) return false;
    }
    return true;
}
bool aether_html_forms_query(const struct aether_html_document *d, const struct aether_html_forms *f,
    uint16_t submitter, char *out, size_t cap, uint16_t *form) {
    if (!d || !f || !out || !cap || !form) return false;
    const struct aether_html_control *button=aether_html_control_const(f,submitter);
    if (!button || !button->form || (button->flags&AETHER_HTML_ATTR_DISABLED)) return false;
    uint16_t owner=button->form;
    const char *method=aether_html_string(d,d->nodes[owner].method);
    if (equal(method,"post") || equal(method,"dialog")) return false;
    size_t at=0; out[0]=0;
    for (unsigned i=0; i<f->count; ++i) {
        const struct aether_html_control *c=&f->controls[i];
        if (c->form!=owner || (c->flags&AETHER_HTML_ATTR_DISABLED)) continue;
        if ((c->flags&AETHER_HTML_ATTR_REQUIRED) &&
            ((c->kind==AETHER_CONTROL_TEXT && !c->length) ||
             (c->kind==AETHER_CONTROL_CHECKBOX && !c->checked))) return false;
        if (c->kind==AETHER_CONTROL_RADIO && (c->flags&AETHER_HTML_ATTR_REQUIRED)) {
            bool selected=false;
            for (unsigned j=0; j<f->count; ++j)
                if (same_group(d,c,&f->controls[j]) && f->controls[j].checked) selected=true;
            if (!selected) return false;
        }
        const char *name=aether_html_string(d,d->nodes[c->node].name);
        if (!*name || (c->kind==AETHER_CONTROL_CHECKBOX && !c->checked) ||
            (c->kind==AETHER_CONTROL_RADIO && !c->checked) ||
            (c->kind==AETHER_CONTROL_SUBMIT && c->node!=submitter)) continue;
        if ((at && !put(out,cap,&at,'&')) || !encode(out,cap,&at,name) ||
            !put(out,cap,&at,'=') || !encode(out,cap,&at,c->value)) return false;
    }
    *form=owner; return true;
}
