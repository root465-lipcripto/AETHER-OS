#include "html_document.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct aether_html_document doc;
static struct aether_html_layout layout;
static void parse(const char *s, unsigned columns) {
    assert(aether_html_parse(&doc,(const uint8_t *)s,strlen(s))==AETHER_HTML_OK);
    assert(aether_html_layout_document(&doc,columns,&layout)==AETHER_HTML_OK);
}
static size_t rendered(char *out, size_t cap) {
    size_t n=0; uint16_t y=0;
    for (uint32_t i=0; i<layout.count && n+2<cap; ++i) {
        struct aether_html_glyph g=layout.glyphs[i];
        while (y<g.y && n+1<cap) { out[n++]='\n'; ++y; }
        out[n++]=g.codepoint<128 ? (char)g.codepoint : '?';
    }
    out[n]=0; return n;
}
int main(void) {
    char text[512];
    parse("<!doctype html><html><head><title>Test</title><style>"
          "p {color: #123456} .hot {font-weight:bold} #x {color: red}"
          "</style></head><body><p class='hot' id='x'>Hello &amp; "
          "<a href='next.html#part'>world</a>!</p><script>hidden <b>stuff</b></script>"
          "<p>  One\n two   three</p></body></html>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"Hello & world!") && strstr(text,"One two three"));
    assert(!strstr(text,"hidden") && !strstr(text,"Test"));
    assert(doc.title && !strcmp(aether_html_string(&doc,doc.nodes[doc.title].first ?
        doc.nodes[doc.nodes[doc.title].first].text : doc.nodes[0].text),"Test"));
    assert(layout.glyphs[0].color==0xffff0000u && (layout.glyphs[0].flags&AETHER_HTML_GLYPH_BOLD));
    uint16_t link=0;
    for (uint32_t i=0; i<layout.count; ++i) if (layout.glyphs[i].link) {
        struct aether_html_glyph g=layout.glyphs[i]; link=g.link;
        assert(aether_html_link_at(&layout,g.x,g.y)==link); break;
    }
    assert(link && !strcmp(aether_html_string(&doc,doc.nodes[link].href),"next.html#part"));
    parse("<h1>Title</h1><p>one two three four</p><pre>a  b\nc</pre>",8);
    assert(layout.glyphs[0].scale==2 && layout.height>=6);
    rendered(text,sizeof(text)); assert(strstr(text,"a  b\nc"));
    parse("<div id='part' style='color:#abc;display:block'>A&#x1f600;&#65;&nbsp;B</div>"
          "<span style='display:none'>hidden</span>",40);
    assert(layout.count==5 && layout.glyphs[1].codepoint==0x1f600 &&
           layout.glyphs[2].codepoint=='A' && layout.glyphs[3].codepoint==160);
    assert(layout.glyphs[0].color==0xffaabbccu);
    parse("<head><title>T</title><body><p>first<p>second",40);
    rendered(text,sizeof(text)); assert(strstr(text,"first\nsecond"));
    parse("<ol><li>first</li><li>second</li></ol><ul><li>third</li></ul>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"1. first") && strstr(text,"2. second") && strstr(text,"* third"));
    parse("<ol start='4'><li>four</li><li value='9'>nine</li><li>ten</li></ol>"
          "<ol start='-2'><li>negative</li><li value='0'>zero</li></ol>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"4. four") && strstr(text,"9. nine") && strstr(text,"10. ten") &&
           strstr(text,"-2. negative") && strstr(text,"0. zero"));
    parse("<ol reversed><li>three</li><li value='7'>seven</li><li>six</li></ol>"
          "<ol reversed start='2'><li>two</li><li>one</li><li>zero</li></ol>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"3. three") && strstr(text,"7. seven") && strstr(text,"6. six") &&
           strstr(text,"2. two") && strstr(text,"1. one") && strstr(text,"0. zero"));
    parse("<ol type='a'><li>alpha</li><li>beta</li></ol>"
          "<ol type='A' start='27'><li>AA</li></ol>"
          "<ol type='i' start='4'><li>four</li><li>five</li></ol>"
          "<ol type='I' start='4000'><li>bounded fallback</li></ol>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"a. alpha") && strstr(text,"b. beta") && strstr(text,"AA. AA") &&
           strstr(text,"iv. four") && strstr(text,"v. five") && strstr(text,"4000. bounded fallback"));
    parse("<ol start='1000000000'><li>first</li><li>second</li></ol>"
          "<ol start='4x'><li>still one</li></ol>",40);
    rendered(text,sizeof(text));
    assert(strstr(text,"1. first") && strstr(text,"2. second") && strstr(text,"1. still one"));
    parse("<custom><span>ok</span></custom><p>after</p>",40);
    rendered(text,sizeof(text)); assert(strstr(text,"ok\nafter"));
    parse("<script>ignored </scriptx><p>also hidden</p></script><p>visible</p>",40);
    rendered(text,sizeof(text)); assert(!strstr(text,"hidden") && strstr(text,"visible"));
    char rules[2048]="<style>";
    for (unsigned i=0; i<=AETHER_HTML_RULES_MAX; ++i) strcat(rules,"p{color:red}");
    strcat(rules,"</style>");
    assert(aether_html_parse(&doc,(const uint8_t *)rules,strlen(rules))==AETHER_HTML_LIMIT);
    static uint8_t large[AETHER_HTML_SOURCE_MAX+1];
    assert(aether_html_parse(&doc,large,sizeof(large))==AETHER_HTML_LIMIT);
    assert(aether_html_parse(&doc,0,1)==AETHER_HTML_INVALID);
    assert(aether_html_layout_document(&doc,2,&layout)==AETHER_HTML_INVALID);
    puts("HTML document and layout tests passed");
    return 0;
}
