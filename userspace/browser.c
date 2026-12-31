#include "include/aether.h"
#include "include/window_client.h"
#include "html_document.h"
#include "html_forms.h"
#include "include/input_keys.h"
#include "browser_font.h"
#include "browser_url.h"
#include "dns.h"
#include "http.h"

#define W AETHER_WINDOW_MAXIMIZED_WIDTH
#define H AETHER_WINDOW_MAXIMIZED_HEIGHT
#define CELL_W 6u
#define CELL_H 9u
#define HISTORY 16u
#define ADDRESS AETHER_BROWSER_URL_MAX
#define PAPER UINT32_C(0xfff8fafc)
#define BAR UINT32_C(0xff20344d)
#define INK UINT32_C(0xffd8e3ef)
#define ACCENT UINT32_C(0xff64b5ff)

struct page {
    struct aether_html_document document;
    struct aether_html_layout layout;
    struct aether_html_forms forms;
    uint8_t source[AETHER_HTML_SOURCE_MAX + 1u];
};
struct visit { char address[ADDRESS]; uint32_t scroll; };
static struct page *page, *scratch;
static uint32_t *canvas;
static struct visit history[HISTORY];
static unsigned history_count, history_at;
static struct aether_window_client client;
static struct aether_window_reply reply;
static uint32_t window, width=440, height=260, scroll_line;
static uint64_t network;
static bool editing, mouse_down;
static char address_input[ADDRESS];
static size_t input_length;
static const char *status_line="G GO  B BACK  F FORWARD  J/K SCROLL  Q CLOSE";
static const char *load_error;
static const char home[] =
    "<html><head><title>AETHER Web</title><style>"
    "h1 { color: #1859a9 } .note { color: #486a87 }"
    "</style></head><body><h1>AETHER Web</h1>"
    "<p>Welcome to the native AETHER document browser.</p>"
    "<p>Open a local HTML document with <b>G</b>, then enter "
    "<a href='file:index.html'>index.html</a> or another AFS root filename.</p>"
    "<p class='note'>Network pages require IPv6. HTTPS requires a provisioned trust bundle.</p>"
    "<p class='note'>Use J/K to scroll, B/F for history, R to reload, "
    "and Q to close. Links can be clicked.</p>"
    "</body></html>";

static size_t length(const char *s) { size_t n=0; while (s[n]) ++n; return n; }
static bool same(const char *a, const char *b) {
    size_t i=0; while (a[i] && a[i]==b[i]) ++i; return a[i]==b[i];
}
static bool prefix(const char *s, const char *p) {
    size_t i=0; while (p[i] && s[i]==p[i]) ++i; return !p[i];
}
static void copy(char *out, size_t cap, const char *in) {
    size_t i=0; while (i+1u<cap && in[i]) { out[i]=in[i]; ++i; } out[i]=0;
}
static unsigned columns(void) { return width>16u ? (width-16u)/CELL_W : 0; }
static unsigned rows_visible(void) { return height>58u ? (height-58u)/CELL_H : 0; }
static void dot(int x, int y, uint32_t color) {
    if (x>=0 && y>=0 && (unsigned)x<width && (unsigned)y<height)
        canvas[(size_t)(unsigned)y*W+(unsigned)x]=color;
}
static void glyph(int x, int y, uint32_t cp, unsigned scale, uint32_t color, unsigned flags) {
    uint8_t bits[7]; aether_browser_glyph(cp,bits);
    for (unsigned row=0; row<7; ++row)
        for (unsigned col=0; col<5; ++col) if (bits[row] & (16u>>col))
            for (unsigned dy=0; dy<scale; ++dy) for (unsigned dx=0; dx<scale; ++dx) {
                int px=x+(int)(col*scale+dx), py=y+(int)(row*scale+dy);
                if (flags&AETHER_HTML_GLYPH_ITALIC) px+=(int)((6u-row)*scale/6u);
                dot(px,py,color);
                if ((flags&AETHER_HTML_GLYPH_BOLD) && col<4) dot(px+1,py,color);
            }
    if (flags&AETHER_HTML_GLYPH_UNDERLINE)
        for (unsigned i=0; i<5u*scale; ++i) dot(x+(int)i,y+(int)(8u*scale-1u),color);
}
static void label(int x, int y, const char *s, uint32_t color, unsigned max) {
    for (unsigned i=0; s[i] && i<max; ++i) glyph(x+(int)(i*CELL_W),y,(uint8_t)s[i],1,color,0);
}
static bool fill(int x, int y, unsigned w, unsigned h, uint32_t color) {
    return w && h && aether_window_client_buffer_fill(&client,window,x,y,w,h,color,&reply);
}
static bool flush_canvas(void) {
    for (unsigned y=0; y<height; y+=16) for (unsigned x=0; x<width; x+=16) {
        unsigned tw=width-x<16u ? width-x : 16u, th=height-y<16u ? height-y : 16u;
        for (;;) {
            uint32_t color=0;
            for (unsigned dy=0; dy<th && !color; ++dy)
                for (unsigned dx=0; dx<tw; ++dx)
                    if ((color=canvas[(size_t)(y+dy)*W+x+dx])!=0) break;
            if (!color) break;
            struct aether_window_bitmap bitmap={.request={
                .operation=AETHER_WINDOW_BITMAP,.version=AETHER_WINDOW_PROTOCOL_VERSION,
                .window=window,.x=(int32_t)x,.y=(int32_t)y,.width=tw,.height=th,.color=color
            }};
            for (unsigned dy=0; dy<th; ++dy) for (unsigned dx=0; dx<tw; ++dx) {
                size_t at=(size_t)(y+dy)*W+x+dx;
                if (canvas[at]==color) { bitmap.rows[dy]|=(uint16_t)(0x8000u>>dx); canvas[at]=0; }
            }
            if (!aether_window_client_bitmap(&client,&bitmap,&reply)) return false;
        }
    }
    return aether_window_client_present(&client,window,&reply);
}
static bool draw(void) {
    if (!width || !height) return false;
    if (!fill(0,0,width,height,PAPER)) return false;
    if (width<120 || height<100) {
        label(4,4,"Window too small",0xff202830u,width/CELL_W);
        return flush_canvas();
    }
    if (!fill(0,0,width,28,BAR) || !fill(0,height-20u,width,20,BAR)) return false;
    label(8,4,editing ? "Address" : "AETHER Web",ACCENT,(width-16u)/CELL_W);
    const char *address=editing ? address_input : history[history_at].address;
    label(8,16,address,INK,(width-16u)/CELL_W);
    label(8,(int)height-14,status_line,INK,(width-16u)/CELL_W);
    unsigned visible=rows_visible();
    for (uint32_t i=0; i<page->layout.count; ++i) {
        const struct aether_html_glyph *g=&page->layout.glyphs[i];
        if (g->y<scroll_line || g->y+g->scale>scroll_line+visible) continue;
        int x=8+(int)g->x*(int)CELL_W, y=34+(int)(g->y-scroll_line)*(int)CELL_H;
        glyph(x,y,g->codepoint,g->scale,g->color,g->flags);
    }
    return flush_canvas();
}
static void clamp_scroll(void) {
    unsigned visible=rows_visible();
    uint32_t max=page->layout.height>visible ? page->layout.height-visible : 0;
    if (scroll_line>max) scroll_line=max;
}
/* Addresses use the flat AFS namespace. A fragment selects an element ID. */
static bool normalize(const char *input, char out[ADDRESS]) {
    if (same(input,"home:")) { copy(out,ADDRESS,"home:"); return true; }
    if (prefix(input,"http://") || prefix(input,"https://")) {
        struct aether_browser_url parsed;
        if (!aether_browser_http_url(input,&parsed)) return false;
        copy(out,ADDRESS,input); return true;
    }
    if (history_count && (prefix(history[history_at].address,"http://") ||
        prefix(history[history_at].address,"https://")) &&
        !prefix(input,"file:"))
        return aether_browser_http_resolve(history[history_at].address,input,out);
    const char *s=prefix(input,"file:") ? input+5 : input;
    if (*s=='#') {
        const char *current=history[history_at].address;
        if (!prefix(current,"file:")) return false;
        size_t n=0; while (current[n] && current[n]!='#' && n+1u<ADDRESS) { out[n]=current[n]; ++n; }
        size_t i=0; while (s[i] && n+1u<ADDRESS) out[n++]=s[i++];
        if (s[i]) return false;
        out[n]=0; return true;
    }
    if (*s=='/') ++s;
    size_t n=0; out[n++]='f'; out[n++]='i'; out[n++]='l'; out[n++]='e'; out[n++]=':';
    size_t file=0;
    while (*s && *s!='#' && *s!='?') {
        unsigned char c=(unsigned char)*s++;
        if (c<33 || c>126 || c=='/' || c==':' || ++file>56u || n+1u>=ADDRESS) return false;
        out[n++]=(char)c;
    }
    if (!file || (file==1 && out[5]=='.') || (file==2 && out[5]=='.' && out[6]=='.')) return false;
    while (*s && n+1u<ADDRESS) out[n++]=*s++;
    if (*s) return false;
    out[n]=0; return true;
}
static bool start_network(void) {
    if (network) return true;
    static const char image[]="network";
    static const struct aether_task_file_cap iid_cap={
        .name="ipv6-iid.key", .name_length=sizeof("ipv6-iid.key")-1u,
        .rights=AETHER_TASK_RIGHT_AFS_READ
    };
    int64_t child=aether_syscall6(AETHER_SYS_TASK_CREATE_WITH_CAPS,(uintptr_t)image,
        sizeof(image)-1u,AETHER_TASK_RIGHT_NET,(uintptr_t)&iid_cap,1,0);
    if (child<=0) return false;
    network=(uint64_t)child; return true;
}
static void retry_delay(void) {
    uint64_t start=(uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS)-start<10u)
        (void)aether_call0(AETHER_SYS_YIELD);
}
static bool fetch_network(struct aether_browser_url *url, uint8_t *body, size_t *length) {
    struct aether_browser_url current=*url;
    uint64_t start=(uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (unsigned redirects=0; redirects<=AETHER_BROWSER_REDIRECT_MAX; ++redirects) {
        uint8_t address[16];
        if (current.literal) {
            for (unsigned i=0; i<16; ++i) address[i]=current.address[i];
        } else {
            struct aether_dns_answers answers;
            enum aether_dns_status dns_result;
            do {
                dns_result=aether_dns_resolve_aaaa_system(network,current.host,500,&answers,0);
                if (dns_result==AETHER_DNS_OK && answers.count) break;
                if (dns_result==AETHER_DNS_NO_ENTROPY) {
                    load_error="DNS needs a random source."; return false;
                }
                /* Router advertisements and address validation may still be pending. */
                if (dns_result!=AETHER_DNS_NO_SERVER && dns_result!=AETHER_DNS_TIMEOUT &&
                    dns_result!=AETHER_DNS_TRANSPORT && dns_result!=AETHER_DNS_BUSY) {
                    load_error="IPv6 DNS query was rejected."; return false;
                }
                retry_delay();
            } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS)-start<3000);
            if (dns_result!=AETHER_DNS_OK || !answers.count) return false;
            for (unsigned i=0; i<16; ++i) address[i]=answers.addresses[0][i];
        }
        uint8_t random[2];
        if (aether_call2(AETHER_SYS_RANDOM,(uintptr_t)random,2)!=2) return false;
        uint16_t port=(uint16_t)(49152u+(((unsigned)random[0]<<8|random[1])&0x3fffu));
        struct aether_http_response response;
        enum aether_http_result result;
        uint64_t attempt=(uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        do {
            if (current.secure)
                result=aether_https_get_ipv6(network,address,port,current.port,current.host,current.authority,
                                             current.target,3000,body,AETHER_HTML_SOURCE_MAX,&response);
            else
                result=aether_http_get_ipv6(network,address,port,current.port,current.authority,current.target,
                                            1000,body,AETHER_HTML_SOURCE_MAX,&response);
            if (result==AETHER_HTTP_OK) break;
            if (result==AETHER_HTTP_NO_TRUST) {
                load_error="HTTPS requires a valid trust bundle and system clock."; return false;
            }
            if (result==AETHER_HTTP_TLS) {
                load_error="HTTPS authentication or protocol check failed."; return false;
            }
            if (result==AETHER_HTTP_NO_ENTROPY) {
                load_error="Network security requires a random source."; return false;
            }
            if (result!=AETHER_HTTP_TRANSPORT && result!=AETHER_HTTP_BUSY) return false;
            (void)aether_call0(AETHER_SYS_YIELD);
        } while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS)-attempt<1500);
        if (result!=AETHER_HTTP_OK) return false;
        if (response.status==301 || response.status==302 || response.status==303 ||
            response.status==307 || response.status==308) {
            struct aether_browser_url next;
            if (!aether_browser_http_redirect(response.status,&current,response.location,
                                               redirects,&next)) return false;
            current=next;
            continue;
        }
        if (response.status<200 || response.status>=300) return false;
        *url=current;
        *length=response.length;
        return true;
    }
    return false;
}
struct fetch_job {
    struct aether_browser_url *url;
    uint8_t *body;
    size_t *length;
    unsigned ready;
};
/* Network replies use a separate mailbox from compositor input and replies. */
static uint64_t fetch_worker(void *argument) {
    struct fetch_job *job=argument;
    while (!__atomic_load_n(&job->ready,__ATOMIC_ACQUIRE))
        (void)aether_call0(AETHER_SYS_YIELD);
    return fetch_network(job->url,job->body,job->length) ? 0u : 1u;
}
static bool fetch_http(struct aether_browser_url *url, uint8_t *body, size_t *length) {
    if (!start_network()) { load_error="Network service could not start."; return false; }
    struct fetch_job job={url,body,length,0};
    int64_t worker=aether_thread_create(fetch_worker,&job,8);
    if (worker<=0) { load_error="Network worker could not start."; return false; }
    if (aether_call2(AETHER_SYS_IPC_GRANT,worker,network)!=0 ||
        aether_call2(AETHER_SYS_IPC_GRANT,network,worker)!=0) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE,worker);
        (void)aether_thread_join((uint64_t)worker);
        load_error="Network IPC setup failed.";
        return false;
    }
    __atomic_store_n(&job.ready,1u,__ATOMIC_RELEASE);
    return aether_thread_join((uint64_t)worker)==0;
}
static bool load_page(char address[ADDRESS], uint32_t *anchor) {
    size_t n=0; const char *fragment=0;
    struct aether_browser_url url;
    if (same(address,"home:")) {
        n=sizeof(home)-1u;
        for (size_t i=0; i<n; ++i) scratch->source[i]=(uint8_t)home[i];
    } else if (prefix(address,"http://") || prefix(address,"https://")) {
        if (!aether_browser_http_url(address,&url) || !fetch_http(&url,scratch->source,&n)) return false;
        copy(address,ADDRESS,url.canonical);
        fragment=url.fragment;
    } else {
        if (!prefix(address,"file:")) return false;
        char name[57]; const char *s=address+5;
        while (*s && *s!='#' && *s!='?' && n<56) name[n++]=*s++;
        if (*s && *s!='#' && *s!='?') return false;
        while (*s && *s!='#') ++s;
        if (*s=='#') fragment=s+1;
        name[n]=0;
        int64_t size=aether_syscall6(AETHER_SYS_AFS_READ,(uintptr_t)name,n,0,
                                     (uintptr_t)scratch->source,AETHER_HTML_SOURCE_MAX,0);
        if (size<0 || size>AETHER_HTML_SOURCE_MAX) return false;
        n=(size_t)size;
        if (n==AETHER_HTML_SOURCE_MAX) {
            uint8_t extra;
            if (aether_syscall6(AETHER_SYS_AFS_READ,(uintptr_t)name,length(name),n,
                                (uintptr_t)&extra,1,0)!=0) return false;
        }
    }
    if (columns()<4 || aether_html_parse(&scratch->document,scratch->source,n)!=AETHER_HTML_OK ||
        !aether_html_forms_init(&scratch->document,&scratch->forms) ||
        aether_html_layout_forms(&scratch->document,(uint16_t)columns(),&scratch->layout,
                                 &scratch->forms)!=AETHER_HTML_OK)
        return false;
    *anchor=0;
    if (fragment && *fragment) for (uint32_t i=1; i<scratch->document.node_count; ++i) {
        const struct aether_html_node *node=&scratch->document.nodes[i];
        if (node->id.length && same(aether_html_string(&scratch->document,node->id),fragment) &&
            scratch->layout.node_y[i]!=UINT16_MAX) { *anchor=scratch->layout.node_y[i]; break; }
    }
    return true;
}
static bool navigate(const char *target, bool record) {
    char address[ADDRESS]; uint32_t anchor=0;
    load_error=0;
    if (!normalize(target,address)) { status_line="Unsupported address or URL."; return false; }
    if (!load_page(address,&anchor)) {
        status_line=load_error ? load_error : "Cannot open document or document exceeds limits.";
        return false;
    }
    struct page *old=page; page=scratch; scratch=old;
    if (record) {
        if (history_count) history[history_at].scroll=scroll_line;
        if (history_count && history_at+1u<history_count) history_count=history_at+1u;
        if (history_count==HISTORY) {
            for (unsigned i=1; i<HISTORY; ++i) history[i-1]=history[i];
            --history_count; if (history_at) --history_at;
        }
        history_at=history_count++;
        copy(history[history_at].address,ADDRESS,address);
        history[history_at].scroll=anchor;
    }
    scroll_line=anchor; clamp_scroll();
    status_line="G GO  B BACK  F FORWARD  J/K SCROLL  Q CLOSE";
    return true;
}
static void history_move(int direction) {
    if ((direction<0 && !history_at) || (direction>0 && history_at+1u>=history_count)) return;
    unsigned next=direction<0 ? history_at-1u : history_at+1u;
    uint32_t saved=history[next].scroll, previous_scroll=scroll_line;
    if (navigate(history[next].address,false)) {
        history[history_at].scroll=previous_scroll;
        history_at=next; scroll_line=saved; clamp_scroll();
    }
}
static bool relayout(void) {
    if (columns()<4) return true;
    if (aether_html_layout_forms(&page->document,(uint16_t)columns(),&page->layout,
                                 &page->forms)!=AETHER_HTML_OK)
        return false;
    clamp_scroll(); return true;
}
static void submit_form(uint16_t node) {
    char query[ADDRESS], destination[ADDRESS], target[ADDRESS]; uint16_t form=0;
    const struct aether_html_control *active=aether_html_control_const(&page->forms,node);
    if (active && (active->kind==AETHER_CONTROL_TEXT ||
                   active->kind==AETHER_CONTROL_TEXTAREA)) {
        for (unsigned i=0; i<page->forms.count; ++i) {
            const struct aether_html_control *c=&page->forms.controls[i];
            if (c->form==active->form && c->kind==AETHER_CONTROL_SUBMIT) {
                if (c->flags&AETHER_HTML_ATTR_DISABLED) return;
                node=c->node; break;
            }
        }
    }
    if (!aether_html_forms_query(&page->document,&page->forms,node,query,sizeof(query),&form)) {
        status_line="Form incomplete, unsupported or too large."; return;
    }
    const char *action=aether_html_string(&page->document,page->document.nodes[form].action);
    if (!*action) action=history[history_at].address;
    if (!normalize(action,destination)) { status_line="Unsupported form action."; return; }
    size_t at=0;
    while (destination[at] && destination[at]!='?' && destination[at]!='#') {
        target[at]=destination[at]; ++at;
    }
    size_t fragment=at;
    while (destination[fragment] && destination[fragment]!='#') ++fragment;
    if (at+1u+length(query)+length(destination+fragment)>=sizeof(target)) {
        status_line="Form address is too long."; return;
    }
    target[at++]='?';
    for (size_t i=0; query[i]; ++i) target[at++]=query[i];
    for (size_t i=fragment;; ++i) { target[at++]=destination[i]; if (!destination[i]) break; }
    (void)navigate(target,true);
}
static bool activate_control(uint16_t node) {
    struct aether_html_control *c=aether_html_control(&page->forms,node);
    if (!c || (c->flags&AETHER_HTML_ATTR_DISABLED) || c->kind==AETHER_CONTROL_HIDDEN) return false;
    page->forms.focused=node;
    if (c->kind==AETHER_CONTROL_CHECKBOX) c->checked=!c->checked;
    else if (c->kind==AETHER_CONTROL_RADIO)
        (void)aether_html_forms_radio(&page->document,&page->forms,node,0);
    else if (c->kind==AETHER_CONTROL_SELECT) {
        if (c->flags&AETHER_HTML_ATTR_MULTIPLE)
            (void)aether_html_forms_toggle_option(&page->document,&page->forms,node);
        else (void)aether_html_forms_select(&page->document,&page->forms,node,1);
    }
    else if (c->kind==AETHER_CONTROL_SUBMIT) submit_form(node);
    else c->cursor=c->length;
    return true;
}
static bool form_key(uint32_t key) {
    if (key=='\t') {
        bool visible=false;
        for (unsigned i=0; i<page->forms.count; ++i) {
            uint16_t node=aether_html_forms_next(&page->forms);
            for (uint32_t j=0; j<page->layout.count; ++j) {
                const struct aether_html_glyph *g=&page->layout.glyphs[j];
                if (g->control!=node) continue;
                visible=true;
                if (g->y<scroll_line) scroll_line=g->y;
                else if (rows_visible() && g->y>=scroll_line+rows_visible())
                    scroll_line=g->y-rows_visible()+1u;
                break;
            }
            if (visible) break;
        }
        if (!visible) page->forms.focused=0;
        return true;
    }
    struct aether_html_control *c=aether_html_control(&page->forms,page->forms.focused);
    if (!c) return false;
    if (key==27u) { page->forms.focused=0; return true; }
    if (c->kind==AETHER_CONTROL_RADIO &&
        (key==AETHER_KEY_UP || key==AETHER_KEY_LEFT ||
         key==AETHER_KEY_DOWN || key==AETHER_KEY_RIGHT)) {
        (void)aether_html_forms_radio(&page->document,&page->forms,c->node,
            key==AETHER_KEY_UP || key==AETHER_KEY_LEFT ? -1 : 1);
        return true;
    }
    if (c->kind==AETHER_CONTROL_SELECT &&
        (key==AETHER_KEY_UP || key==AETHER_KEY_LEFT ||
         key==AETHER_KEY_DOWN || key==AETHER_KEY_RIGHT)) {
        (void)aether_html_forms_select(&page->document,&page->forms,c->node,
            key==AETHER_KEY_UP || key==AETHER_KEY_LEFT ? -1 : 1);
        return true;
    }
    if (key=='\r' || key=='\n') {
        if (c->kind==AETHER_CONTROL_TEXTAREA) {
            (void)aether_html_forms_edit(&page->forms,'\n'); return true;
        }
        if (c->kind==AETHER_CONTROL_CHECKBOX) c->checked=!c->checked;
        else if (c->kind==AETHER_CONTROL_RADIO)
            (void)aether_html_forms_radio(&page->document,&page->forms,c->node,0);
        else if (c->kind==AETHER_CONTROL_SELECT) return true;
        else submit_form(c->node);
        return true;
    }
    if (key==' ' && c->kind==AETHER_CONTROL_CHECKBOX) { c->checked=!c->checked; return true; }
    if (key==' ' && c->kind==AETHER_CONTROL_RADIO) {
        (void)aether_html_forms_radio(&page->document,&page->forms,c->node,0); return true;
    }
    if (key==' ' && c->kind==AETHER_CONTROL_SELECT) {
        if (c->flags&AETHER_HTML_ATTR_MULTIPLE)
            (void)aether_html_forms_toggle_option(&page->document,&page->forms,c->node);
        else (void)aether_html_forms_select(&page->document,&page->forms,c->node,1);
        return true;
    }
    if (key==' ' && c->kind==AETHER_CONTROL_SUBMIT) { submit_form(c->node); return true; }
    if (c->kind==AETHER_CONTROL_TEXT || c->kind==AETHER_CONTROL_TEXTAREA) {
        (void)aether_html_forms_edit(&page->forms,key); return true;
    }
    return true;
}
int64_t aether_main(void) {
    size_t pages=(sizeof(struct page)+AETHER_PAGE_SIZE-1u)/AETHER_PAGE_SIZE;
    page=aether_memory_map(pages); scratch=aether_memory_map(pages);
    canvas=aether_memory_map((W*H*sizeof(uint32_t)+AETHER_PAGE_SIZE-1u)/AETHER_PAGE_SIZE);
    if (!page || !scratch || !canvas || !aether_window_client_connect(&client) ||
        !aether_window_client_open(&client,80,40,width,height,&window,&reply)) return 1;
    /* Begin router discovery while local pages render, before the first request. */
    (void)start_network();
    if ((!navigate("file:index.html",true) && !navigate("home:",true)) || !draw()) return 2;
    (void)aether_window_client_title(&client, window, "BROWSER", &reply);
    aether_write("AETHER BROWSER READY\n",sizeof("AETHER BROWSER READY\n")-1u);
    for (;;) {
        struct aether_window_event event;
        if (!aether_window_client_event(&client,&event)) return 3;
        bool redraw=false;
        if (event.type==AETHER_WINDOW_EVENT_RESIZE) {
            width=event.code&0xffffu; height=event.code>>16;
            if (!width || !height || width>W || height>H || !relayout()) return 4;
            redraw=true;
        } else if (event.type==AETHER_WINDOW_EVENT_KEY ||
                   event.type==AETHER_WINDOW_EVENT_CLOSE_REQUEST) {
            bool close_requested=event.type==AETHER_WINDOW_EVENT_CLOSE_REQUEST;
            uint32_t key=close_requested ? 'q' : event.code;
            if (editing && !close_requested) {
                if (key==27) { editing=false; status_line="Address cancelled"; }
                else if (key=='\r' || key=='\n') { editing=false; (void)navigate(address_input,true); }
                else if ((key==8 || key==127) && input_length) address_input[--input_length]=0;
                else if (key>=32 && key<=126 && input_length+1u<ADDRESS) {
                    address_input[input_length++]=(char)key; address_input[input_length]=0;
                }
                redraw=true;
            } else if (!close_requested && form_key(key)) {
                if (!relayout()) return 4;
                redraw=true;
            } else if (key=='q') {
                (void)aether_window_client_close(&client,window,&reply);
                if (network) {
                    (void)aether_call1(AETHER_SYS_TASK_TERMINATE,network);
                    (void)aether_call1(AETHER_SYS_TASK_WAIT,network);
                }
                aether_write("AETHER BROWSER CLOSED\n",sizeof("AETHER BROWSER CLOSED\n")-1u);
                return 0;
            } else if (key=='g') {
                editing=true; input_length=0; address_input[0]=0;
                status_line="Enter address, Enter opens"; redraw=true;
            } else if (key=='b' || key=='f') { history_move(key=='b' ? -1 : 1); redraw=true; }
            else if (key=='r') { (void)navigate(history[history_at].address,false); redraw=true; }
            else if (key=='j' || key=='d') {
                scroll_line+=key=='j' ? 1u : rows_visible(); clamp_scroll(); redraw=true;
            } else if (key=='k' || key=='u') {
                unsigned amount=key=='k' ? 1u : rows_visible();
                scroll_line=scroll_line>amount ? scroll_line-amount : 0; redraw=true;
            }
        } else if (event.type==AETHER_WINDOW_EVENT_MOUSE) {
            int x=(int16_t)(event.code&0xffffu), y=(int16_t)(event.code>>16);
            if (event.wheel_delta && height>20u && x>=8 && y>=34 &&
                (unsigned)y<height-20u) {
                unsigned amount=(unsigned)(event.wheel_delta>0 ? event.wheel_delta :
                                           -event.wheel_delta)*3u;
                if (event.wheel_delta>0)
                    scroll_line=scroll_line>amount ? scroll_line-amount : 0;
                else if (scroll_line<=UINT32_MAX-amount) scroll_line+=amount;
                clamp_scroll(); redraw=true;
            }
            bool down=(event.buttons&1u)!=0;
            if (down && !mouse_down) {
                if (x>=8 && y>=34 && (unsigned)y<height-20u) {
                    uint16_t control=aether_html_control_at(&page->layout,
                        (uint16_t)((x-8)/(int)CELL_W),scroll_line+(uint32_t)(y-34)/CELL_H);
                    uint16_t link=aether_html_link_at(&page->layout,(uint16_t)((x-8)/(int)CELL_W),
                                                      scroll_line+(uint32_t)(y-34)/CELL_H);
                    if (control && activate_control(control)) {
                        if (!relayout()) return 4;
                        redraw=true;
                    } else if (link && link<page->document.node_count) {
                        const char *href=aether_html_string(&page->document,page->document.nodes[link].href);
                        (void)navigate(href,true); redraw=true;
                    }
                }
            }
            mouse_down=down;
        }
        if (redraw && !draw()) return 5;
    }
}
