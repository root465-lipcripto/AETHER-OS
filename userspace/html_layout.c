#include "html_document.h"
#include "html_forms.h"

static bool ws(char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n' || c=='\f'; }
static char lc(char c) { return c>='A' && c<='Z' ? (char)(c+32) : c; }
static size_t length(const char *s) { size_t n=0; while (s[n]) ++n; return n; }
static bool eq(const char *s, size_t n, const char *v) {
    size_t i=0; while (i<n && v[i] && lc(s[i])==v[i]) ++i;
    return i==n && !v[i];
}
static void trim(const char **s, size_t *n) {
    while (*n && ws(**s)) { ++*s; --*n; }
    while (*n && ws((*s)[*n-1])) --*n;
}
static int hex(char c) {
    c=lc(c); return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1;
}
static bool color(const char *s, size_t n, uint32_t *out) {
    static const struct { const char *name; uint32_t value; } names[] = {
        {"black",0xff000000},{"white",0xffffffff},{"red",0xffff0000},{"green",0xff008000},
        {"blue",0xff0000ff},{"navy",0xff000080},{"gray",0xff808080},{"grey",0xff808080},
        {"purple",0xff800080},{"orange",0xffffa500},{"teal",0xff008080}
    };
    if (n && s[0]=='#' && (n==4 || n==7)) {
        uint32_t v=0;
        for (size_t i=1; i<n; ++i) {
            int h=hex(s[i]); if (h<0) return false;
            v=(v<<4)|(unsigned)h;
            if (n==4) v=(v<<4)|(unsigned)h;
        }
        *out=0xff000000u|v; return true;
    }
    for (size_t i=0; i<sizeof(names)/sizeof(names[0]); ++i)
        if (eq(s,n,names[i].name)) { *out=names[i].value; return true; }
    return false;
}
static void declarations(struct aether_html_style *st, const char *s, size_t n) {
    for (size_t i=0; i<n;) {
        size_t a=i; while (i<n && s[i]!=':' && s[i]!=';') ++i;
        if (i==n || s[i]!=':') { if (i<n) ++i; continue; }
        size_t k=i-a; const char *key=s+a; trim(&key,&k);
        a=++i; while (i<n && s[i]!=';') ++i;
        size_t v=i-a; const char *value=s+a; trim(&value,&v); if (i<n) ++i;
        uint32_t c;
        if (eq(key,k,"color") && color(value,v,&c)) {
            st->color=c; st->set|=AETHER_HTML_STYLE_COLOR;
        } else if (eq(key,k,"font-weight") &&
                   (eq(value,v,"bold") || eq(value,v,"normal") || eq(value,v,"700") || eq(value,v,"400"))) {
            st->bold=eq(value,v,"bold") || eq(value,v,"700"); st->set|=AETHER_HTML_STYLE_WEIGHT;
        } else if (eq(key,k,"display") &&
                   (eq(value,v,"none") || eq(value,v,"block") || eq(value,v,"inline"))) {
            st->display=eq(value,v,"none") ? AETHER_HTML_NONE :
                        eq(value,v,"block") ? AETHER_HTML_BLOCK : AETHER_HTML_INLINE;
            st->set|=AETHER_HTML_STYLE_DISPLAY;
        } else if (eq(key,k,"white-space") && (eq(value,v,"pre") || eq(value,v,"normal"))) {
            st->pre=eq(value,v,"pre"); st->set|=AETHER_HTML_STYLE_SPACE;
        } else if (eq(key,k,"text-decoration") && (eq(value,v,"underline") || eq(value,v,"none"))) {
            st->underline=eq(value,v,"underline"); st->set|=AETHER_HTML_STYLE_DECORATION;
        } else if (eq(key,k,"font-style") && (eq(value,v,"italic") || eq(value,v,"normal"))) {
            st->italic=eq(value,v,"italic"); st->set|=AETHER_HTML_STYLE_ITALIC;
        } else if (eq(key,k,"font-size") && v>=3 && lc(value[v-2])=='p' && lc(value[v-1])=='x') {
            unsigned size=0; bool valid=true;
            for (size_t j=0; j<v-2; ++j) {
                if (value[j]<'0' || value[j]>'9' || size>100) { valid=false; break; }
                size=size*10u+(unsigned)(value[j]-'0');
            }
            if (valid && size>=8 && size<=32) {
                st->scale=size>=16 ? 2 : 1; st->set|=AETHER_HTML_STYLE_SIZE;
            }
        }
    }
}
static void apply(struct aether_html_style *dst, const struct aether_html_style *src) {
    if (src->set&AETHER_HTML_STYLE_COLOR) dst->color=src->color;
    if (src->set&AETHER_HTML_STYLE_WEIGHT) dst->bold=src->bold;
    if (src->set&AETHER_HTML_STYLE_SIZE) dst->scale=src->scale;
    if (src->set&AETHER_HTML_STYLE_DISPLAY) dst->display=src->display;
    if (src->set&AETHER_HTML_STYLE_SPACE) dst->pre=src->pre;
    if (src->set&AETHER_HTML_STYLE_DECORATION) dst->underline=src->underline;
    if (src->set&AETHER_HTML_STYLE_ITALIC) dst->italic=src->italic;
}
static const char *tag_string(unsigned tag) {
    static const char *const names[] = {"","", "html","head","body","title","style","script",
        "p","div","span","h1","h2","h3","a","br","hr","ul","ol","li","pre","b",
        "strong","i","em","meta","link","img","form","input","button","select","option",
        "label","textarea"};
    return tag<sizeof(names)/sizeof(names[0]) ? names[tag] : "";
}
static bool has_class(const char *s, const char *name) {
    size_t n=length(name);
    while (*s) {
        while (ws(*s)) ++s;
        const char *start=s; while (*s && !ws(*s)) ++s;
        if ((size_t)(s-start)==n) {
            size_t i=0; while (i<n && start[i]==name[i]) ++i;
            if (i==n) return true;
        }
    }
    return false;
}
static bool matches(const struct aether_html_document *d, const struct aether_html_node *node,
                    const char *selector) {
    if (*selector=='.') return has_class(aether_html_string(d,node->class_name),selector+1);
    if (*selector=='#') {
        const char *id=aether_html_string(d,node->id);
        size_t i=0; while (id[i] && selector[i+1] && id[i]==selector[i+1]) ++i;
        return !id[i] && !selector[i+1];
    }
    return eq(tag_string(node->tag),length(tag_string(node->tag)),selector);
}
/* Parse simple selectors and declarations from style elements in source order. */
bool aether_html_parse_styles(struct aether_html_document *d) {
    for (uint32_t node=1; node<d->node_count; ++node) {
        if (d->nodes[node].tag!=AETHER_HTML_STYLE || !d->nodes[node].first) continue;
        const struct aether_html_node *text=&d->nodes[d->nodes[node].first];
        const char *s=aether_html_string(d,text->text); size_t n=text->text.length;
        for (size_t i=0; i<n;) {
            while (i<n && ws(s[i])) ++i;
            if (i+1<n && s[i]=='/' && s[i+1]=='*') {
                i+=2; while (i+1<n && !(s[i]=='*' && s[i+1]=='/')) ++i;
                i=i+1<n ? i+2 : n; continue;
            }
            size_t a=i; while (i<n && s[i]!='{' && s[i]!='}') ++i;
            if (i==n) break;
            if (s[i]=='}') { ++i; continue; }
            size_t k=i-a; const char *selector=s+a; trim(&selector,&k);
            size_t body=++i; while (i<n && s[i]!='}') ++i;
            if (i==n) break;
            bool valid=k>0 && k<sizeof(d->rules[0].selector);
            for (size_t j=0; valid && j<k; ++j)
                if (!(selector[j]>='a' && selector[j]<='z') &&
                    !(selector[j]>='A' && selector[j]<='Z') &&
                    !(selector[j]>='0' && selector[j]<='9') &&
                    selector[j]!='-' && selector[j]!='_' &&
                    !(j==0 && (selector[j]=='.' || selector[j]=='#'))) valid=false;
            if (valid) {
                if (d->rule_count>=AETHER_HTML_RULES_MAX) return false;
                struct aether_html_rule *r=&d->rules[d->rule_count++];
                for (size_t j=0; j<k; ++j) r->selector[j]=(selector[0]=='#' || selector[0]=='.') ?
                    selector[j] : lc(selector[j]);
                r->selector[k]=0;
                r->specificity=selector[0]=='#' ? 3 : selector[0]=='.' ? 2 : 1;
                declarations(&r->style,s+body,i-body);
            }
            ++i;
        }
    }
    return true;
}
static struct aether_html_style node_style(const struct aether_html_document *d,
    const struct aether_html_node *n, struct aether_html_style inherited) {
    struct aether_html_style st=inherited;
    st.display=AETHER_HTML_INLINE; st.set=0;
    switch (n->tag) {
    case AETHER_HTML_HEAD: case AETHER_HTML_TITLE: case AETHER_HTML_STYLE:
    case AETHER_HTML_SCRIPT: case AETHER_HTML_META: case AETHER_HTML_LINK: case AETHER_HTML_OPTION:
        st.display=AETHER_HTML_NONE; break;
    case AETHER_HTML_HTML: case AETHER_HTML_BODY: case AETHER_HTML_P: case AETHER_HTML_DIV:
    case AETHER_HTML_FORM:
    case AETHER_HTML_UL: case AETHER_HTML_OL: case AETHER_HTML_LI: case AETHER_HTML_HR:
        st.display=AETHER_HTML_BLOCK; break;
    case AETHER_HTML_H1: case AETHER_HTML_H2: case AETHER_HTML_H3:
        st.display=AETHER_HTML_BLOCK; st.bold=1; st.scale=n->tag==AETHER_HTML_H3 ? 1 : 2; break;
    case AETHER_HTML_PRE: st.display=AETHER_HTML_BLOCK; st.pre=1; break;
    case AETHER_HTML_B: case AETHER_HTML_STRONG: st.bold=1; break;
    case AETHER_HTML_I: case AETHER_HTML_EM: st.italic=1; break;
    case AETHER_HTML_A:
        if (n->href.length) { st.color=0xff1859a9u; st.underline=1; } break;
    default: break;
    }
    for (unsigned specificity=1; specificity<=3; ++specificity)
        for (uint32_t i=0; i<d->rule_count; ++i)
            if (d->rules[i].specificity==specificity && matches(d,n,d->rules[i].selector))
                apply(&st,&d->rules[i].style);
    if (n->style.length) {
        struct aether_html_style inline_style={0};
        declarations(&inline_style,aether_html_string(d,n->style),n->style.length);
        apply(&st,&inline_style);
    }
    return st;
}

static uint32_t decode(const char *s, size_t n, size_t *used) {
    unsigned char a=(unsigned char)s[0]; *used=1;
    if (a<0x80) return a;
    unsigned count=a>=0xc2 && a<=0xdf ? 2 : a>=0xe0 && a<=0xef ? 3 :
                   a>=0xf0 && a<=0xf4 ? 4 : 0;
    if (!count || count>n) return 0xfffd;
    uint32_t cp=a & (0x7fu>>count);
    for (unsigned i=1; i<count; ++i) {
        unsigned char c=(unsigned char)s[i]; if ((c&0xc0)!=0x80) return 0xfffd;
        cp=(cp<<6)|(c&63);
    }
    if ((count==3 && cp<0x800) || (count==4 && cp<0x10000) ||
        cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff)) return 0xfffd;
    *used=count; return cp;
}
struct flow {
    struct aether_html_layout *out;
    uint32_t x,y;
    uint16_t columns;
    uint8_t line_scale;
    bool pending;
    uint16_t control;
};
static void newline(struct flow *f, bool force) {
    if (f->x || force) f->y+=f->line_scale ? f->line_scale : 1u;
    f->x=0; f->line_scale=1; f->pending=false;
}
static bool glyph(struct flow *f, uint32_t cp, struct aether_html_style st, uint16_t link) {
    unsigned scale=st.scale ? st.scale : 1;
    if (scale>f->columns) scale=1;
    if (f->x+scale>f->columns) newline(f,false);
    if (f->out->count>=AETHER_HTML_GLYPHS_MAX || f->y>65530u) return false;
    struct aether_html_glyph *g=&f->out->glyphs[f->out->count++];
    *g=(struct aether_html_glyph){cp,(uint16_t)f->x,(uint16_t)f->y,link,f->control,(uint8_t)scale,
        (uint8_t)((st.bold ? AETHER_HTML_GLYPH_BOLD : 0u) |
                  (st.underline ? AETHER_HTML_GLYPH_UNDERLINE : 0u) |
                  (st.italic ? AETHER_HTML_GLYPH_ITALIC : 0u)),st.color};
    f->x+=scale; if (scale>f->line_scale) f->line_scale=(uint8_t)scale;
    return true;
}
static bool text(struct flow *f, const char *s, size_t n, struct aether_html_style st, uint16_t link) {
    for (size_t i=0; i<n;) {
        size_t used; uint32_t cp=decode(s+i,n-i,&used);
        if (cp<128 && ws((char)cp)) {
            if (st.pre) {
                if (cp=='\n') newline(f,true);
                else {
                    unsigned count=cp=='\t' ? 4 : 1;
                    for (unsigned k=0; k<count; ++k) if (!glyph(f,' ',st,link)) return false;
                }
            } else if (f->x) f->pending=true;
            i+=used; continue;
        }
        if (!st.pre) {
            size_t j=i; unsigned word=0;
            while (j<n) {
                size_t step; uint32_t c=decode(s+j,n-j,&step);
                if (c<128 && ws((char)c)) break;
                ++word; j+=step;
            }
            unsigned scale=st.scale ? st.scale : 1;
            if (f->pending && f->x && f->x+(word+1u)*scale>f->columns) newline(f,false);
            else if (f->pending && f->x && !glyph(f,' ',st,link)) return false;
            f->pending=false;
            while (i<j) {
                cp=decode(s+i,j-i,&used); i+=used;
                if (!glyph(f,cp,st,link)) return false;
            }
        } else {
            if (!glyph(f,cp,st,link)) return false;
            i+=used;
        }
    }
    return true;
}

static bool control(struct flow *f, const struct aether_html_document *d,
    const struct aether_html_control *c, struct aether_html_style st, bool focused) {
    if (c->kind==AETHER_CONTROL_HIDDEN) return true;
    st.scale=1; st.underline=0; st.bold=0;
    st.color=(c->flags&AETHER_HTML_ATTR_DISABLED) ? 0xff808080u :
             focused ? 0xff1859a9u : 0xff36566fu;
    unsigned width=c->kind==AETHER_CONTROL_TEXT || c->kind==AETHER_CONTROL_SELECT ? 16u :
                   c->kind==AETHER_CONTROL_TEXTAREA ? 18u :
                   c->kind==AETHER_CONTROL_CHECKBOX || c->kind==AETHER_CONTROL_RADIO ? 3u : 8u;
    if (c->kind==AETHER_CONTROL_TEXTAREA) {
        if (f->x || f->pending) newline(f,false);
    } else if (f->pending && f->x && f->x+width+1u>f->columns) newline(f,false);
    else if (f->pending && f->x && !glyph(f,' ',st,0)) return false;
    f->pending=false;
    if (width>f->columns) width=f->columns;
    if (f->x+width>f->columns) newline(f,false);
    f->control=c->node;
    if (c->kind==AETHER_CONTROL_TEXTAREA) {
        if (!glyph(f,'+',st,0)) return false;
        for (unsigned i=0; i<16u; ++i) if (!glyph(f,'-',st,0)) return false;
        if (!glyph(f,'+',st,0)) return false;
        newline(f,true);
        uint32_t codepoints[AETHER_HTML_VALUE_MAX];
        uint16_t rows[AETHER_HTML_VALUE_MAX+1u], columns[AETHER_HTML_VALUE_MAX+1u];
        unsigned count=0,row=0,column=0,cursor_row=0,cursor_column=0;
        for (size_t at=0; at<c->length && count<AETHER_HTML_VALUE_MAX;) {
            if (at==c->cursor) { cursor_row=row; cursor_column=column; }
            size_t used; uint32_t cp=decode(c->value+at,c->length-at,&used);
            codepoints[count]=cp; rows[count]=(uint16_t)row; columns[count]=(uint16_t)column;
            ++count; at+=used;
            if (cp=='\n') { ++row; column=0; }
            else if (++column>=14u) { ++row; column=0; }
        }
        if (c->cursor==c->length) { cursor_row=row; cursor_column=column; }
        unsigned first_row=cursor_row>1u ? cursor_row-1u : 0u;
        for (unsigned line=0; line<2u; ++line) {
            if (!glyph(f,'|',st,0)) return false;
            for (unsigned col=0; col<14u; ++col) {
                uint32_t cp='_';
                unsigned target_row=first_row+line;
                for (unsigned i=0; i<count; ++i) {
                    if (rows[i]==target_row && columns[i]==col && codepoints[i]!='\n') {
                        cp=codepoints[i]; break;
                    }
                }
                if (focused && target_row==cursor_row && col==cursor_column) cp='|';
                if (cp<32u || cp>126u) cp='?';
                if (!glyph(f,cp,st,0)) return false;
            }
            if (!glyph(f,'|',st,0)) return false;
            if (line==0u) newline(f,true);
        }
        if (!glyph(f,'+',st,0)) return false;
        for (unsigned i=0; i<16u; ++i) if (!glyph(f,'-',st,0)) return false;
        if (!glyph(f,'+',st,0)) return false;
        f->control=0; f->pending=true;
        return true;
    }
    if (!glyph(f,c->kind==AETHER_CONTROL_RADIO ? '(' : '[',st,0)) return false;
    if (c->kind==AETHER_CONTROL_TEXT) {
        uint32_t chars[AETHER_HTML_VALUE_MAX];
        unsigned count=0, cursor=0;
        for (size_t at=0; at<c->length && count<AETHER_HTML_VALUE_MAX;) {
            size_t used;
            if (at<c->cursor) cursor=count+1u;
            chars[count++]=decode(c->value+at,c->length-at,&used);
            at+=used;
        }
        unsigned start=focused && cursor>=width-2u ? cursor-(width-3u) : 0;
        for (unsigned i=0; i<width-2u; ++i) {
            unsigned at=start+i;
            uint32_t cp=at<count ? chars[at] : '_';
            if (cp<32) cp='?';
            if (focused && at==cursor) cp='|';
            if (!glyph(f,cp,st,0)) return false;
        }
    } else if (c->kind==AETHER_CONTROL_SELECT) {
        size_t at=0;
        bool multiple=(c->flags&AETHER_HTML_ATTR_MULTIPLE)!=0;
        if (multiple && width>2u && !glyph(f,c->checked ? '+' : '-',st,0)) return false;
        unsigned text_width=width-(multiple ? 3u : 2u);
        for (unsigned i=0; i<text_width; ++i) {
            uint32_t cp=' ';
            if (at<c->length) {
                size_t used;
                cp=decode(c->value+at,c->length-at,&used); at+=used;
                if (cp<32 || cp>126) cp='?';
            }
            if (!glyph(f,cp,st,0)) return false;
        }
    } else if (c->kind==AETHER_CONTROL_CHECKBOX) {
        if (!glyph(f,c->checked ? 'X' : ' ',st,0)) return false;
    } else if (c->kind==AETHER_CONTROL_RADIO) {
        if (!glyph(f,c->checked ? 'o' : ' ',st,0)) return false;
    } else {
        const char *label="Submit";
        const struct aether_html_node *n=&d->nodes[c->node];
        if (n->tag==AETHER_HTML_BUTTON && n->first && d->nodes[n->first].tag==AETHER_HTML_TEXT)
            label=aether_html_string(d,d->nodes[n->first].text);
        else if (c->length) label=c->value;
        for (unsigned i=0; i<width-2u; ++i) {
            uint32_t cp=*label ? (uint8_t)*label++ : ' ';
            if (cp<32 || cp>126) cp='?';
            if (!glyph(f,cp,st,0)) return false;
        }
    }
    if (!glyph(f,c->kind==AETHER_CONTROL_RADIO ? ')' : ']',st,0)) return false;
    f->control=0;
    return true;
}

static bool same_id(const struct aether_html_document *d, struct aether_html_slice a,
                    struct aether_html_slice b) {
    if (!a.length || a.length!=b.length) return false;
    const char *left=aether_html_string(d,a), *right=aether_html_string(d,b);
    for (unsigned i=0; i<a.length; ++i) if (left[i]!=right[i]) return false;
    return true;
}

static uint16_t label_control(const struct aether_html_document *d,
    const struct aether_html_forms *forms, uint16_t label) {
    const struct aether_html_node *n=&d->nodes[label];
    if (n->label_for.length) {
        for (unsigned i=0; i<forms->count; ++i) {
            const struct aether_html_control *c=&forms->controls[i];
            if (c->kind!=AETHER_CONTROL_HIDDEN &&
                same_id(d,n->label_for,d->nodes[c->node].id)) return c->node;
        }
        return 0;
    }
    for (unsigned i=0; i<forms->count; ++i) {
        const struct aether_html_control *c=&forms->controls[i];
        if (c->kind==AETHER_CONTROL_HIDDEN) continue;
        for (uint16_t parent=d->nodes[c->node].parent; parent; parent=d->nodes[parent].parent)
            if (parent==label) return c->node;
    }
    return 0;
}

static int32_t list_item_number(const struct aether_html_document *d, uint16_t id) {
    const struct aether_html_node *item = &d->nodes[id];
    if (!item->parent || d->nodes[item->parent].tag != AETHER_HTML_OL) return 0;
    const struct aether_html_node *list = &d->nodes[item->parent];
    int32_t number = list->list_number;
    if (!list->list_number_present) {
        number = list->list_reversed ? 0 : 1;
        if (list->list_reversed)
            for (uint16_t sibling=d->nodes[item->parent].first; sibling; sibling=d->nodes[sibling].next)
                if (d->nodes[sibling].tag==AETHER_HTML_LI && number<999999999) ++number;
    }
    for (uint16_t sibling = d->nodes[item->parent].first; sibling; sibling = d->nodes[sibling].next) {
        const struct aether_html_node *entry = &d->nodes[sibling];
        if (entry->tag != AETHER_HTML_LI) continue;
        if (entry->list_number_present) number = entry->list_number;
        if (sibling == id) return number;
        if (list->list_reversed) { if (number > -999999999) --number; }
        else if (number < 999999999) ++number;
    }
    return 0;
}

static bool list_marker(struct flow *f, struct aether_html_style st, uint16_t link,
    const struct aether_html_document *d, const struct aether_html_node *list, int32_t number) {
    if (list->tag != AETHER_HTML_OL) return glyph(f, '*', st, link);
    const char *type = "1";
    if (list->type.length) type = aether_html_string(d,list->type);
    char marker[20]; unsigned count=0;
    if (number > 0 && (type[0]=='a' || type[0]=='A') && !type[1]) {
        uint32_t value=(uint32_t)number;
        do { value--; marker[count++]=(char)((type[0]=='a'?'a':'A')+value%26u); value/=26u; }
        while (value && count<sizeof(marker)-1u);
        while (count) if (!glyph(f,(uint8_t)marker[--count],st,link)) return false;
    } else if (number > 0 && number <= 3999 && (type[0]=='i' || type[0]=='I') && !type[1]) {
        static const struct { uint16_t value; char upper[3]; } roman[] = {
            {1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},{100,"C"},{90,"XC"},
            {50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}
        };
        unsigned remaining=(unsigned)number;
        for (unsigned i=0; i<sizeof(roman)/sizeof(roman[0]); ++i)
            while (remaining>=roman[i].value) {
                remaining-=roman[i].value;
                for (const char *c=roman[i].upper; *c; ++c) {
                    char out=type[0]=='i' && *c>='A' && *c<='Z' ? (char)(*c+32) : *c;
                    if (!glyph(f,(uint8_t)out,st,link)) return false;
                }
            }
    } else {
        bool negative=number<0;
        uint32_t magnitude=negative ? (uint32_t)(-(number+1))+1u : (uint32_t)number;
        if (negative && !glyph(f,'-',st,link)) return false;
        do { marker[count++]=(char)('0'+magnitude%10u); magnitude/=10u; }
        while (magnitude && count<sizeof(marker));
        while (count) if (!glyph(f,(uint8_t)marker[--count],st,link)) return false;
    }
    return glyph(f,'.',st,link);
}

enum aether_html_result aether_html_layout_forms(const struct aether_html_document *d,
    uint16_t columns, struct aether_html_layout *out, const struct aether_html_forms *forms) {
    if (!d || !out || !d->node_count || columns<4 || columns>256) return AETHER_HTML_INVALID;
    out->count=0; out->height=0;
    for (uint32_t i=0; i<AETHER_HTML_NODES_MAX; ++i) out->node_y[i]=UINT16_MAX;
    struct flow f={out,0,0,columns,1,false,0};
    struct frame { struct aether_html_style style; uint16_t node,link,control; }
        stack[AETHER_HTML_DEPTH_MAX+1];
    unsigned depth=1;
    stack[0]=(struct frame){{.color=0xff202830u,.scale=1},0,0,0};
    uint16_t id=d->nodes[0].first;
    while (id || depth>1) {
        if (id) {
            if (depth>AETHER_HTML_DEPTH_MAX || id>=d->node_count) return AETHER_HTML_INVALID;
            const struct aether_html_node *n=&d->nodes[id];
            struct aether_html_style st=node_style(d,n,stack[depth-1].style);
            uint16_t link=stack[depth-1].link;
            uint16_t active_control=stack[depth-1].control;
            if (n->tag==AETHER_HTML_A && n->href.length) link=id;
            if (n->tag==AETHER_HTML_LABEL && forms && !active_control)
                active_control=label_control(d,forms,id);
            if (st.display==AETHER_HTML_NONE) { id=n->next; continue; }
            if (n->tag==AETHER_HTML_INPUT || n->tag==AETHER_HTML_BUTTON ||
                n->tag==AETHER_HTML_SELECT || n->tag==AETHER_HTML_TEXTAREA) {
                const struct aether_html_control *c=aether_html_control_const(forms,id);
                if (c && !control(&f,d,c,st,forms->focused==id)) return AETHER_HTML_LIMIT;
                id=n->next; continue;
            }
            if (n->tag==AETHER_HTML_TEXT) {
                f.control=link ? 0 : active_control;
                if (!text(&f,aether_html_string(d,n->text),n->text.length,st,link)) return AETHER_HTML_LIMIT;
                f.control=0;
                id=n->next; continue;
            }
            if (st.display==AETHER_HTML_BLOCK) newline(&f,false);
            out->node_y[id]=(uint16_t)f.y;
            if (n->tag==AETHER_HTML_BR || n->tag==AETHER_HTML_HR) newline(&f,true);
            if (n->tag==AETHER_HTML_LI) {
                if (!n->parent || !list_marker(&f,st,link,d,&d->nodes[n->parent],
                    list_item_number(d,id))) return AETHER_HTML_LIMIT;
                f.pending=true;
            }
            stack[depth++]=(struct frame){st,id,link,active_control};
            if (n->first) { id=n->first; continue; }
            id=0;
        } else {
            struct frame frame=stack[--depth];
            const struct aether_html_node *n=&d->nodes[frame.node];
            if (frame.style.display==AETHER_HTML_BLOCK) newline(&f,false);
            id=n->next;
        }
    }
    out->height=f.y+(f.x ? f.line_scale : 0u);
    return AETHER_HTML_OK;
}
enum aether_html_result aether_html_layout_document(const struct aether_html_document *d,
    uint16_t columns, struct aether_html_layout *out) {
    return aether_html_layout_forms(d,columns,out,0);
}
uint16_t aether_html_control_at(const struct aether_html_layout *layout, uint16_t x, uint32_t y) {
    if (!layout) return 0;
    for (uint32_t i=0; i<layout->count; ++i) {
        const struct aether_html_glyph *g=&layout->glyphs[i];
        if (g->control && x>=g->x && x<(uint32_t)g->x+g->scale &&
            y>=g->y && y<(uint32_t)g->y+g->scale) return g->control;
    }
    return 0;
}
uint16_t aether_html_link_at(const struct aether_html_layout *layout, uint16_t x, uint32_t y) {
    if (!layout) return 0;
    for (uint32_t i=0; i<layout->count; ++i) {
        const struct aether_html_glyph *g=&layout->glyphs[i];
        if (g->link && x>=g->x && x<(uint32_t)g->x+g->scale &&
            y>=g->y && y<(uint32_t)g->y+g->scale) return g->link;
    }
    return 0;
}
