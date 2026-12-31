#include "html_forms.h"
#include "include/input_keys.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct aether_html_document doc;
static struct aether_html_layout layout;
static struct aether_html_forms forms;
static uint16_t node(const char *name) {
    for (unsigned i=0; i<forms.count; ++i) {
        uint16_t id=forms.controls[i].node;
        if (!strcmp(aether_html_string(&doc,doc.nodes[id].name),name)) return id;
    }
    return 0;
}
int main(void) {
    const char html[]="<form action='results.html' method='GET'>"
        "<input name='q' required><input type='checkbox' name='all' value='yes' checked>"
        "<input type='hidden' name='lang' value='en'><input name='ignored' disabled value='x'>"
        "<button name='go' value='search'>Search</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)html,strlen(html))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==5);
    uint16_t q=node("q"), all=node("all"), go=node("go"), form=0;
    assert(q && all && go);
    char query[256];
    assert(!aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(aether_html_forms_next(&forms)==q);
    assert(aether_html_forms_edit(&forms,'a'));
    assert(aether_html_forms_edit(&forms,' '));
    assert(aether_html_forms_edit(&forms,'&'));
    assert(aether_html_forms_edit(&forms,AETHER_KEY_LEFT));
    assert(aether_html_forms_edit(&forms,8));
    assert(!strcmp(aether_html_control(&forms,q)->value,"a&"));
    assert(aether_html_forms_next(&forms)==all);
    assert(aether_html_forms_next(&forms)==go);
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"q=a%26&all=yes&lang=en&go=search"));
    assert(!strcmp(aether_html_string(&doc,doc.nodes[form].action),"results.html"));
    assert(!aether_html_forms_query(&doc,&forms,go,query,5,&form));
    assert(aether_html_layout_forms(&doc,40,&layout,&forms)==AETHER_HTML_OK);
    bool found=false;
    for (unsigned i=0; i<layout.count; ++i) {
        struct aether_html_glyph g=layout.glyphs[i];
        if (g.control==q) {
            assert(aether_html_control_at(&layout,g.x,g.y)==q); found=true; break;
        }
    }
    assert(found);
    const char labels[]="<form><label for='mail'>Email address <a href='help'>Help</a></label>"
        "<input id='mail' name='email'><label><input type='checkbox' name='terms'>"
        "Accept terms</label></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)labels,strlen(labels))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==2);
    uint16_t email=forms.controls[0].node, terms=forms.controls[1].node;
    assert(aether_html_layout_forms(&doc,40,&layout,&forms)==AETHER_HTML_OK);
    bool explicit_label=false, implicit_label=false, link_kept_separate=false;
    for (unsigned i=0; i<layout.count; ++i) {
        const struct aether_html_glyph *g=&layout.glyphs[i];
        if (g->codepoint=='E' && g->control==email) explicit_label=true;
        if (g->codepoint=='A' && g->control==terms) implicit_label=true;
        if (g->codepoint=='H' && g->link && !g->control) link_kept_separate=true;
    }
    assert(explicit_label && implicit_label && link_kept_separate);
    assert(aether_html_control_at(&layout,layout.glyphs[0].x,layout.glyphs[0].y)==email);
    const char multiple_html[]="<form><select name='topic' multiple required>"
        "<option value='one' selected>One</option><option disabled value='skip'>Skip</option>"
        "<option value='two words'>Two words</option><option>Three</option></select>"
        "<button name='go' value='1'>Go</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)multiple_html,strlen(multiple_html))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==2);
    uint16_t topics=forms.controls[0].node; go=forms.controls[1].node;
    assert(forms.controls[0].flags&AETHER_HTML_ATTR_MULTIPLE);
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"topic=one&go=1"));
    assert(aether_html_forms_select(&doc,&forms,topics,1));
    assert(!strcmp(forms.controls[0].value,"two words"));
    assert(aether_html_forms_toggle_option(&doc,&forms,topics));
    assert(aether_html_forms_select(&doc,&forms,topics,1));
    assert(aether_html_forms_toggle_option(&doc,&forms,topics));
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"topic=one&topic=two+words&topic=Three&go=1"));
    assert(aether_html_forms_toggle_option(&doc,&forms,topics));
    assert(aether_html_forms_select(&doc,&forms,topics,-1));
    assert(aether_html_forms_toggle_option(&doc,&forms,topics));
    assert(aether_html_forms_select(&doc,&forms,topics,-1));
    assert(aether_html_forms_toggle_option(&doc,&forms,topics));
    assert(!aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    const char radios[]="<form><input type='radio' name='mode' value='slow' required>"
        "<input type='radio' name='mode' value='fast' checked>"
        "<input type='radio' name='other' checked><button name='go' value='1'>Go</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)radios,strlen(radios))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==4);
    uint16_t slow=forms.controls[0].node, fast=forms.controls[1].node;
    go=forms.controls[3].node;
    assert(!forms.controls[0].checked && forms.controls[1].checked && forms.controls[2].checked);
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"mode=fast&other=on&go=1"));
    assert(aether_html_forms_radio(&doc,&forms,fast,-1));
    assert(forms.focused==slow && forms.controls[0].checked && !forms.controls[1].checked);
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"mode=slow&other=on&go=1"));
    assert(aether_html_forms_radio(&doc,&forms,fast,0));
    assert(forms.controls[1].checked && !forms.controls[0].checked);
    assert(aether_html_layout_forms(&doc,40,&layout,&forms)==AETHER_HTML_OK);
    found=false;
    for (unsigned i=0; i<layout.count; ++i) {
        struct aether_html_glyph g=layout.glyphs[i];
        if (g.control==fast && g.codepoint=='(') { found=true; break; }
    }
    assert(found);
    const char required_radio[]="<form><input type='radio' name='x' required>"
        "<input type='radio' name='x'><button>Go</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)required_radio,strlen(required_radio))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms));
    assert(!aether_html_forms_query(&doc,&forms,forms.controls[2].node,query,sizeof(query),&form));
    const char post[]="<form method='post'><input name='x'><button>Send</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)post,strlen(post))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms));
    assert(!aether_html_forms_query(&doc,&forms,forms.controls[1].node,query,sizeof(query),&form));
    const char unicode[]="<form><input name='q' value='é猫'><input type='checkbox' "
        "name='empty' value='' checked><input type='checkbox' name='default' checked>"
        "<button>Go</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)unicode,strlen(unicode))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms));
    q=node("q");
    assert(aether_html_forms_query(&doc,&forms,forms.controls[3].node,query,sizeof(query),&form));
    assert(!strcmp(query,"q=%C3%A9%E7%8C%AB&empty=&default=on"));
    assert(aether_html_forms_next(&forms)==q);
    assert(aether_html_forms_edit(&forms,AETHER_KEY_LEFT));
    assert(aether_html_forms_edit(&forms,8));
    assert(!strcmp(aether_html_control(&forms,q)->value,"猫"));
    assert(aether_html_forms_edit(&forms,AETHER_KEY_DELETE));
    assert(!strcmp(aether_html_control(&forms,q)->value,""));
    assert(aether_html_forms_query(&doc,&forms,forms.controls[3].node,query,sizeof(query),&form));
    assert(!strcmp(query,"q=&empty=&default=on"));
    assert(aether_html_forms_edit(&forms,'x'));
    assert(aether_html_forms_query(&doc,&forms,forms.controls[3].node,query,sizeof(query),&form));
    assert(!strcmp(query,"q=x&empty=&default=on"));
    const char select_html[]="<form><select name='color' required>"
        "<option value='red'>Red</option><option disabled value='skip'>Skip</option>"
        "<option value='blue sky' selected>Blue sky</option></select>"
        "<select name='label'><option> Green &amp; Gold </option><option>Other</option></select>"
        "<button name='go' value='1'>Go</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)select_html,strlen(select_html))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==3);
    uint16_t color=node("color"), label=node("label"); go=forms.controls[2].node;
    assert(color && label && !strcmp(aether_html_control(&forms,color)->value,"blue sky"));
    assert(!strcmp(aether_html_control(&forms,label)->value,"Green & Gold"));
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"color=blue+sky&label=Green+%26+Gold&go=1"));
    assert(aether_html_forms_select(&doc,&forms,color,1));
    assert(!strcmp(aether_html_control(&forms,color)->value,"red"));
    assert(aether_html_forms_select(&doc,&forms,color,-1));
    assert(!strcmp(aether_html_control(&forms,color)->value,"blue sky"));
    assert(aether_html_layout_forms(&doc,40,&layout,&forms)==AETHER_HTML_OK);
    found=false;
    for (unsigned i=0; i<layout.count; ++i) {
        struct aether_html_glyph g=layout.glyphs[i];
        if (g.control==color && g.codepoint=='[') { found=true; break; }
    }
    assert(found);
    const char textarea_html[]="<form><textarea name='note' required>first\nsecond</textarea>"
        "<button name='send' value='1'>Send</button></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)textarea_html,strlen(textarea_html))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==2);
    uint16_t note=node("note"); go=node("send");
    assert(note && go && forms.controls[0].kind==AETHER_CONTROL_TEXTAREA);
    assert(!strcmp(aether_html_control(&forms,note)->value,"first\nsecond"));
    assert(aether_html_layout_forms(&doc,40,&layout,&forms)==AETHER_HTML_OK);
    found=false;
    for (unsigned i=0; i<layout.count; ++i) {
        const struct aether_html_glyph *g=&layout.glyphs[i];
        if (g->control==note && g->codepoint=='+') {
            assert(aether_html_control_at(&layout,g->x,g->y)==note); found=true; break;
        }
    }
    assert(found && aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"note=first%0D%0Asecond&send=1"));
    forms.focused=note;
    assert(aether_html_forms_edit(&forms,AETHER_KEY_HOME));
    assert(forms.controls[0].cursor==6u);
    assert(aether_html_forms_edit(&forms,AETHER_KEY_UP));
    assert(forms.controls[0].cursor==0u);
    assert(aether_html_forms_edit(&forms,AETHER_KEY_END));
    assert(forms.controls[0].cursor==5u);
    assert(aether_html_forms_edit(&forms,AETHER_KEY_DOWN));
    assert(forms.controls[0].cursor==11u);
    assert(aether_html_forms_edit(&forms,AETHER_KEY_UP));
    assert(forms.controls[0].cursor==5u);
    assert(aether_html_forms_edit(&forms,'!'));
    assert(aether_html_forms_edit(&forms,AETHER_KEY_END));
    assert(aether_html_forms_edit(&forms,'\n'));
    assert(aether_html_forms_edit(&forms,8));
    assert(!strcmp(forms.controls[0].value,"first!\nsecond"));
    assert(aether_html_forms_query(&doc,&forms,go,query,sizeof(query),&form));
    assert(!strcmp(query,"note=first%21%0D%0Asecond&send=1"));
    const char textarea_markup[]="<form><textarea name='literal'>Use <b>&amp;</b></textarea></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)textarea_markup,strlen(textarea_markup))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==1);
    assert(!strcmp(forms.controls[0].value,"Use <b>&</b>"));
    const char textarea_utf8[]="<form><textarea name='unicode'>a€\nxy</textarea></form>";
    assert(aether_html_parse(&doc,(const uint8_t *)textarea_utf8,strlen(textarea_utf8))==AETHER_HTML_OK);
    assert(aether_html_forms_init(&doc,&forms) && forms.count==1);
    forms.focused=forms.controls[0].node;
    assert(aether_html_forms_edit(&forms,AETHER_KEY_UP));
    assert(forms.controls[0].cursor==4u);
    assert(aether_html_forms_edit(&forms,'!'));
    assert(!strcmp(forms.controls[0].value,"a€!\nxy"));
    char many[1024]="<form>";
    for (unsigned i=0; i<=AETHER_HTML_CONTROLS_MAX; ++i) strcat(many,"<input>");
    strcat(many,"</form>");
    assert(aether_html_parse(&doc,(const uint8_t *)many,strlen(many))==AETHER_HTML_OK);
    assert(!aether_html_forms_init(&doc,&forms));
    puts("HTML form controls and GET encoding tests passed");
    return 0;
}
