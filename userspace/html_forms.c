#include "html_forms.h"
#include "include/input_keys.h"

static char lower(char c) { return c>='A' && c<='Z' ? (char)(c+32) : c; }
static bool equal(const char *s, const char *word) {
    unsigned i=0; while (s[i] && word[i] && lower(s[i])==word[i]) ++i;
    return !s[i] && !word[i];
}
static unsigned length(const char *s) { unsigned n=0; while (s[n]) ++n; return n; }
static unsigned next_utf8(const char *s, unsigned size, unsigned at) {
    if (at>=size) return at;
    uint8_t first=(uint8_t)s[at];
    unsigned bytes=first>=0xf0u && first<=0xf4u ? 4u :
                   first>=0xe0u && first<=0xefu ? 3u :
                   first>=0xc2u && first<=0xdfu ? 2u : 1u;
    if (at+bytes>size) return at+1u;
    for (unsigned i=1; i<bytes; ++i)
        if (((uint8_t)s[at+i]&0xc0u)!=0x80u) return at+1u;
    return at+bytes;
}
static bool option_is_selected(const struct aether_html_forms *f, uint16_t node) {
    return (f->option_selected[node>>3] & (uint8_t)(1u<<(node&7u))) != 0;
}
static void option_set_selected(struct aether_html_forms *f, uint16_t node, bool selected) {
    uint8_t mask=(uint8_t)(1u<<(node&7u));
    if (selected) f->option_selected[node>>3] |= mask;
    else f->option_selected[node>>3] &= (uint8_t)~mask;
}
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
static bool option_append(const struct aether_html_document *d, uint16_t node,
    struct aether_html_control *c, unsigned depth, bool *pending_space) {
    if (depth>AETHER_HTML_DEPTH_MAX) return false;
    const struct aether_html_node *n=&d->nodes[node];
    if (n->tag==AETHER_HTML_TEXT) {
        const char *s=aether_html_string(d,n->text);
        for (size_t i=0; i<n->text.length;) {
            unsigned char ch=(unsigned char)s[i];
            if (ch==' ' || ch=='\t' || ch=='\r' || ch=='\n' || ch=='\f') {
                if (c->length) *pending_space=true;
                ++i; continue;
            }
            size_t bytes=ch<0x80 ? 1u : ch>=0xf0 ? 4u : ch>=0xe0 ? 3u : ch>=0xc0 ? 2u : 1u;
            if (i+bytes>n->text.length ||
                c->length+bytes+(*pending_space ? 1u : 0u)>=AETHER_HTML_VALUE_MAX) return false;
            if (*pending_space) c->value[c->length++]=' ';
            *pending_space=false;
            for (size_t j=0; j<bytes; ++j) c->value[c->length++]=s[i++];
        }
        return true;
    }
    for (uint16_t child=n->first; child; child=d->nodes[child].next)
        if (!option_append(d,child,c,depth+1u,pending_space)) return false;
    return true;
}
static bool select_option_value(const struct aether_html_document *d,
    struct aether_html_control *c, uint16_t option) {
    if (!option || option>=d->node_count || d->nodes[option].tag!=AETHER_HTML_OPTION) return false;
    const struct aether_html_node *n=&d->nodes[option];
    c->length=0; c->cursor=0; c->value[0]=0;
    if (n->form_flags&AETHER_HTML_ATTR_VALUE_PRESENT) {
        const char *value=aether_html_string(d,n->value);
        unsigned size=length(value);
        if (size>=AETHER_HTML_VALUE_MAX) return false;
        for (unsigned i=0; i<=size; ++i) c->value[i]=value[i];
        c->length=c->cursor=size;
    } else {
        bool pending_space=false;
        for (uint16_t child=n->first; child; child=d->nodes[child].next)
            if (!option_append(d,child,c,0,&pending_space)) return false;
        c->value[c->length]=0; c->cursor=c->length;
    }
    c->selected_option=option;
    return true;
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
    for (unsigned i=0; i<sizeof(f->option_selected); ++i) f->option_selected[i]=0;
    for (uint16_t i=1; i<d->node_count; ++i) {
        const struct aether_html_node *n=&d->nodes[i];
        if (n->tag!=AETHER_HTML_INPUT && n->tag!=AETHER_HTML_BUTTON &&
            n->tag!=AETHER_HTML_SELECT && n->tag!=AETHER_HTML_TEXTAREA) continue;
        const char *type=aether_html_string(d,n->type);
        enum aether_control_kind kind;
        if (n->tag==AETHER_HTML_TEXTAREA) kind=AETHER_CONTROL_TEXTAREA;
        else if (n->tag==AETHER_HTML_SELECT) kind=AETHER_CONTROL_SELECT;
        else if (n->tag==AETHER_HTML_BUTTON) {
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
        if (kind==AETHER_CONTROL_TEXTAREA) value="";
        if ((kind==AETHER_CONTROL_CHECKBOX || kind==AETHER_CONTROL_RADIO) &&
            !(n->form_flags&AETHER_HTML_ATTR_VALUE_PRESENT)) value="on";
        unsigned size=length(value);
        if (size>=AETHER_HTML_VALUE_MAX) return false;
        for (unsigned j=0; j<=size; ++j) c->value[j]=value[j];
        c->length=c->cursor=size;
        if (kind==AETHER_CONTROL_TEXTAREA) {
            for (uint16_t child=n->first; child; child=d->nodes[child].next) {
                if (d->nodes[child].tag!=AETHER_HTML_TEXT) continue;
                const struct aether_html_node *text=&d->nodes[child];
                const char *initial=aether_html_string(d,text->text);
                for (unsigned at=0; at<text->text.length; ++at) {
                    char ch=initial[at];
                    if (ch=='\r') {
                        if (at+1u<text->text.length && initial[at+1u]=='\n') ++at;
                        ch='\n';
                    }
                    if (c->length+1u>=AETHER_HTML_VALUE_MAX) return false;
                    c->value[c->length++]=ch;
                }
            }
            c->value[c->length]=0; c->cursor=c->length;
        }
        if (kind==AETHER_CONTROL_SELECT) {
            bool multiple=(n->form_flags&AETHER_HTML_ATTR_MULTIPLE)!=0;
            uint16_t first=0, selected=0;
            for (uint16_t option=n->first; option; option=d->nodes[option].next) {
                if (d->nodes[option].tag!=AETHER_HTML_OPTION) continue;
                if (!first && !(d->nodes[option].form_flags&AETHER_HTML_ATTR_DISABLED)) first=option;
                if ((d->nodes[option].form_flags&AETHER_HTML_ATTR_SELECTED) &&
                    !(d->nodes[option].form_flags&AETHER_HTML_ATTR_DISABLED)) {
                    if (!selected) selected=option;
                    if (multiple) option_set_selected(f,option,true);
                }
            }
            if (!multiple && !selected) selected=first;
            if (multiple) {
                c->selected_option=selected;
                c->active_option=selected ? selected : first;
                c->checked=c->active_option && option_is_selected(f,c->active_option);
                if (c->active_option && !select_option_value(d,c,c->active_option)) return false;
            } else if (selected) {
                if (!select_option_value(d,c,selected)) return false;
                c->active_option=selected;
            }
        }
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
    if (!c || (c->kind!=AETHER_CONTROL_TEXT && c->kind!=AETHER_CONTROL_TEXTAREA) ||
        (c->flags&AETHER_HTML_ATTR_DISABLED)) return false;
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
    else if (key==AETHER_KEY_HOME) {
        if (c->kind==AETHER_CONTROL_TEXTAREA)
            while (c->cursor && c->value[c->cursor-1u]!='\n') --c->cursor;
        else c->cursor=0;
    }
    else if (key==AETHER_KEY_END) {
        if (c->kind==AETHER_CONTROL_TEXTAREA)
            while (c->cursor<c->length && c->value[c->cursor]!='\n') ++c->cursor;
        else c->cursor=c->length;
    }
    else if ((key==AETHER_KEY_UP || key==AETHER_KEY_DOWN) &&
             c->kind==AETHER_CONTROL_TEXTAREA) {
        unsigned line_start=c->cursor;
        while (line_start && c->value[line_start-1u]!='\n') --line_start;
        unsigned column=0;
        for (unsigned at=line_start; at<c->cursor; at=next_utf8(c->value,c->length,at)) ++column;
        if (key==AETHER_KEY_UP) {
            if (!line_start) return true;
            unsigned previous_end=line_start-1u, previous_start=previous_end;
            while (previous_start && c->value[previous_start-1u]!='\n') --previous_start;
            c->cursor=previous_start;
            while (column && c->cursor<previous_end) {
                --column;
                c->cursor=next_utf8(c->value,previous_end,c->cursor);
            }
        } else {
            unsigned line_end=c->cursor;
            while (line_end<c->length && c->value[line_end]!='\n') ++line_end;
            if (line_end==c->length) return true;
            unsigned next_start=line_end+1u, next_end=next_start;
            while (next_end<c->length && c->value[next_end]!='\n') ++next_end;
            c->cursor=next_start;
            while (column && c->cursor<next_end) {
                --column;
                c->cursor=next_utf8(c->value,next_end,c->cursor);
            }
        }
    }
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
    } else if (c->kind==AETHER_CONTROL_TEXTAREA && (key=='\n' || key=='\r') &&
               c->length+1u<AETHER_HTML_VALUE_MAX) {
        for (unsigned i=c->length+1u; i>c->cursor; --i) c->value[i]=c->value[i-1u];
        c->value[c->cursor++]='\n'; ++c->length;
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
bool aether_html_forms_select(const struct aether_html_document *d,
    struct aether_html_forms *f, uint16_t node, int direction) {
    struct aether_html_control *c=f ? aether_html_control(f,node) : 0;
    if (!d || !c || c->kind!=AETHER_CONTROL_SELECT || !direction ||
        (c->flags&AETHER_HTML_ATTR_DISABLED)) return false;
    const struct aether_html_node *select=&d->nodes[node];
    uint16_t first=0, last=0;
    for (uint16_t option=select->first; option; option=d->nodes[option].next) {
        if (d->nodes[option].tag!=AETHER_HTML_OPTION) continue;
        if (!first) first=option;
        last=option;
    }
    if (!first) return false;
    uint16_t candidate=c->active_option ? c->active_option : c->selected_option;
    for (unsigned step=0; step<d->node_count; ++step) {
        if (direction>0) {
            if (!candidate) candidate=first;
            else {
                candidate=d->nodes[candidate].next;
                while (candidate && d->nodes[candidate].tag!=AETHER_HTML_OPTION)
                    candidate=d->nodes[candidate].next;
                if (!candidate) candidate=first;
            }
        } else {
            uint16_t target=candidate ? candidate : first, previous=0;
            for (uint16_t option=select->first; option && option!=target;
                 option=d->nodes[option].next)
                if (d->nodes[option].tag==AETHER_HTML_OPTION) previous=option;
            candidate=previous ? previous : last;
        }
        if (!(d->nodes[candidate].form_flags&AETHER_HTML_ATTR_DISABLED)) {
            c->active_option=candidate;
            c->checked=option_is_selected(f,candidate);
            return select_option_value(d,c,candidate);
        }
    }
    return false;
}
bool aether_html_forms_toggle_option(const struct aether_html_document *d,
    struct aether_html_forms *f, uint16_t node) {
    struct aether_html_control *c=f ? aether_html_control(f,node) : 0;
    if (!d || !c || c->kind!=AETHER_CONTROL_SELECT ||
        !(c->flags&AETHER_HTML_ATTR_MULTIPLE) || !c->active_option ||
        (c->flags&AETHER_HTML_ATTR_DISABLED) ||
        (d->nodes[c->active_option].form_flags&AETHER_HTML_ATTR_DISABLED)) return false;
    bool selected=!option_is_selected(f,c->active_option);
    option_set_selected(f,c->active_option,selected);
    c->checked=selected;
    c->selected_option=0;
    for (uint16_t option=d->nodes[node].first; option; option=d->nodes[option].next)
        if (d->nodes[option].tag==AETHER_HTML_OPTION && option_is_selected(f,option)) {
            c->selected_option=option; break;
        }
    return true;
}
static bool put(char *out, size_t cap, size_t *at, char c) {
    if (*at+1u>=cap) return false;
    out[(*at)++]=c; out[*at]=0; return true;
}
static bool encode(char *out, size_t cap, size_t *at, const char *s) {
    static const char hex[]="0123456789ABCDEF";
    while (*s) {
        unsigned char c=(unsigned char)*s++;
        if (c=='\n') {
            if (!put(out,cap,at,'%') || !put(out,cap,at,'0') || !put(out,cap,at,'D') ||
                !put(out,cap,at,'%') || !put(out,cap,at,'0') || !put(out,cap,at,'A')) return false;
            continue;
        }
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
            (( (c->kind==AETHER_CONTROL_TEXT || c->kind==AETHER_CONTROL_TEXTAREA) && !c->length) ||
             (c->kind==AETHER_CONTROL_CHECKBOX && !c->checked) ||
             (c->kind==AETHER_CONTROL_SELECT &&
              (!(c->flags&AETHER_HTML_ATTR_MULTIPLE) && (!c->selected_option || !c->length))))) return false;
        if (c->kind==AETHER_CONTROL_SELECT && (c->flags&AETHER_HTML_ATTR_REQUIRED) &&
            (c->flags&AETHER_HTML_ATTR_MULTIPLE)) {
            bool selected=false;
            for (uint16_t option=d->nodes[c->node].first; option; option=d->nodes[option].next) {
                if (d->nodes[option].tag!=AETHER_HTML_OPTION || !option_is_selected(f,option)) continue;
                struct aether_html_control value=*c;
                if (select_option_value(d,&value,option) && value.length) selected=true;
            }
            if (!selected) return false;
        }
        if (c->kind==AETHER_CONTROL_RADIO && (c->flags&AETHER_HTML_ATTR_REQUIRED)) {
            bool selected=false;
            for (unsigned j=0; j<f->count; ++j)
                if (same_group(d,c,&f->controls[j]) && f->controls[j].checked) selected=true;
            if (!selected) return false;
        }
        const char *name=aether_html_string(d,d->nodes[c->node].name);
        if (!*name || (c->kind==AETHER_CONTROL_CHECKBOX && !c->checked) ||
            (c->kind==AETHER_CONTROL_RADIO && !c->checked) ||
            (c->kind==AETHER_CONTROL_SELECT && !(c->flags&AETHER_HTML_ATTR_MULTIPLE) &&
             (!c->selected_option || (d->nodes[c->selected_option].form_flags&AETHER_HTML_ATTR_DISABLED))) ||
            (c->kind==AETHER_CONTROL_SUBMIT && c->node!=submitter)) continue;
        if (c->kind==AETHER_CONTROL_SELECT && (c->flags&AETHER_HTML_ATTR_MULTIPLE)) {
            for (uint16_t option=d->nodes[c->node].first; option; option=d->nodes[option].next) {
                if (d->nodes[option].tag!=AETHER_HTML_OPTION || !option_is_selected(f,option) ||
                    (d->nodes[option].form_flags&AETHER_HTML_ATTR_DISABLED)) continue;
                struct aether_html_control value=*c;
                if (!select_option_value(d,&value,option) ||
                    (at && !put(out,cap,&at,'&')) || !encode(out,cap,&at,name) ||
                    !put(out,cap,&at,'=') || !encode(out,cap,&at,value.value)) return false;
            }
            continue;
        }
        if ((at && !put(out,cap,&at,'&')) || !encode(out,cap,&at,name) ||
            !put(out,cap,&at,'=') || !encode(out,cap,&at,c->value)) return false;
    }
    *form=owner; return true;
}
