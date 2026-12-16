#include "test.h"
#include "../parse/tree.h"
#include "../style/style.h"
#include "../layout/ldump.h"
#include "../codec/image.h"
#include "../parse/charset.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { dom_document d; cs_set s; } Doc;
static void doc_style_sheets(Doc *D, uint32_t n) {
    for (uint32_t k = dom_first_child(&D->d, n); k; k = dom_next_sibling(&D->d, k)) {
        if (dom_node_kind(&D->d, k) == DOM_ELEMENT && dom_node_atom(&D->d, k) == T_style) { uint32_t t = dom_first_child(&D->d, k); if (t) { const char *x = dom_node_text(&D->d, t); cs_parse(&D->s, x, (uint32_t)strlen(x), ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0); } }
        doc_style_sheets(D, k);
    }
}
static int doc_open(Doc *D, const char *html) {
    if (!dom_init(&D->d)) return 0;
    html_parse_utf8(&D->d, html, (uint32_t)strlen(html));
    cs_init(&D->s); cs_ua_sheet(&D->s, D->d.quirks == 2);
    doc_style_sheets(D, dom_document_node(&D->d));
    return cs_style_document(&D->s, &D->d, 0);
}
static void doc_close(Doc *D) { cs_free(&D->s); dom_free(&D->d); }
static uint32_t by_id(Doc *D, const char *id) {
    for (uint32_t i = 1; i <= D->d.nodes.high; i++) { if (dom_node_kind(&D->d, i) != DOM_ELEMENT) continue; const char *v = dom_attr_a(&D->d, i, dom_a_atom[A_id]); if (v && !strcmp(v, id)) return i; }
    return 0;
}
static const cstyle *sty(Doc *D, const char *id) { uint32_t n = by_id(D, id); return n ? cs_style(&D->s, cs_node_style(&D->s, n)) : 0; }
#define PXV(v) ((lu)((v) * 64))

static void t_css_cascade(void) {
    Doc D; CHECK(doc_open(&D,
        "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://www.w3.org/TR/html4/strict.dtd\"><html><head><style>"
        "p{color:red} #a{color:green} .c{color:blue} p.c{color:#00f0f0} div p{margin:1px 2px 3px 4px} div>p.d{padding:5px}"
        "#imp{color:red !important} #imp{color:blue} h1+p{margin-top:7px} p:first-child{border-top:2px solid} [lang|=en]{color:#123456}"
        "[title~=foo]{width:11px} input[type=text]{width:50px}"
        "@media print{#pr{color:red}} @media screen{#sc{color:#010203}} @media all and (min-width:1px){#bad{color:red}}"
        "@import 'x.css'; p{color:#abc;;;} ul{margin:}  li{bogus:1;color:rgb(10,20,30)} @page{margin:1in} q{color:}"
        "#sh{font:italic bold 12px/20px Arial,sans-serif} #bgs{background:#fff url(a.gif) no-repeat 10px 20px fixed}"
        "#ls{list-style:square inside} #bd{border:2px dotted #f00} #m2{margin:1px 2px} #m3{margin:1px 2px 3px}"
        "</style></head><body><div id=d><p id=p1 class=\"c d\">x</p><p id=p2>y</p></div>"
        "<p id=a>z</p><p id=imp>i</p><h1>h</h1><p id=adj>adj</p><span lang=en-US id=lg>l</span><span id=t1 title=\"bar foo baz\">t</span>"
        "<a id=hr1 href=\"xaz\">k</a><a id=hr2 href=\"midz\">k</a><input id=in type=text><input id=in2 type=password>"
        "<div id=pr>x</div><div id=sc>y</div><div id=bad>z</div><ul id=ul><li id=li1>1</ul>"
        "<span id=sh>s</span><span id=bgs>b</span><li id=ls>l</li><span id=bd>b</span><span id=m2>m</span><span id=m3>m</span>"
        "</body></html>"));
    const cstyle *c;
    c = sty(&D, "p1"); CHECK(c && c->color == 0xff00f0f0u);
    CHECK(c->margin[0].v == PXV(1) && c->margin[1].v == PXV(2) && c->margin[2].v == PXV(3) && c->margin[3].v == PXV(4));
    CHECK(c->padding[0].v == PXV(5) && c->padding[3].v == PXV(5));
    CHECK(c->border_style[0] == B_SOLID && c->border_w[0] == PXV(2));
    c = sty(&D, "p2"); CHECK(c && c->color == 0xffaabbccu);
    c = sty(&D, "a"); CHECK(c && c->color == 0xff008000u);
    c = sty(&D, "imp"); CHECK(c && c->color == 0xffff0000u);
    c = sty(&D, "adj"); CHECK(c && c->margin[0].v == PXV(7));
    c = sty(&D, "lg"); CHECK(c && c->color == 0xff123456u);
    c = sty(&D, "t1"); CHECK(c && c->width.t == LT_PX && c->width.v == PXV(11));
    c = sty(&D, "hr1"); CHECK(c && c->color == 0xff0000eeu);
    c = sty(&D, "in"); CHECK(c && c->width.v == PXV(50));
    c = sty(&D, "in2"); CHECK(c && c->width.v != PXV(50));
    c = sty(&D, "pr"); CHECK(c && c->color != 0xffff0000u);
    c = sty(&D, "sc"); CHECK(c && c->color == 0xff010203u);
    c = sty(&D, "bad"); CHECK(c && c->color == 0xffff0000u);
    c = sty(&D, "li1"); CHECK(c && c->color == 0xff0a141eu);
    c = sty(&D, "ul"); CHECK(c && c->margin[0].v == PXV(16));
    c = sty(&D, "sh"); CHECK(c && c->font_style == FS_ITALIC && c->font_weight == 700 && c->font_size == PXV(12) && c->line_height.v == PXV(20) && c->font_family == FF_SANS);
    c = sty(&D, "bgs"); CHECK(c && c->bg_color == 0xffffffffu && c->bg_repeat == BGR_NO_REPEAT && c->bg_attach == 1 && c->bg_image != 0);
    c = sty(&D, "ls"); CHECK(c && c->list_type == LS_SQUARE && c->list_pos == 1);
    c = sty(&D, "bd"); CHECK(c && c->border_style[2] == B_DOTTED && c->border_w[1] == PXV(2) && c->border_c[3] == 0xffff0000u);
    c = sty(&D, "m2"); CHECK(c && c->margin[0].v == PXV(1) && c->margin[1].v == PXV(2) && c->margin[2].v == PXV(1) && c->margin[3].v == PXV(2));
    c = sty(&D, "m3"); CHECK(c && c->margin[0].v == PXV(1) && c->margin[1].v == PXV(2) && c->margin[2].v == PXV(3) && c->margin[3].v == PXV(2));
    doc_close(&D);
}
static void t_css_values(void) {
    Doc D; CHECK(doc_open(&D,
        "<html><head><style>"
        "#u{font-size:10px} #u1{margin-left:1in} #u2{margin-left:2.54cm} #u3{margin-left:25.4mm} #u4{margin-left:72pt} #u5{margin-left:6pc} #u6{margin-left:2em;font-size:20px} #u7{margin-left:2ex;font-size:20px}"
        "#pc{width:50%} #neg{margin-top:-5px} #auto{margin-left:auto;margin-right:auto} #big{font-size:larger} #sm{font-size:smaller} #kw{font-size:x-large}"
        "#c1{color:rgb(100%,0%,0%)} #c2{color:#0f0} #c3{color:maroon} #c4{color:RGB( 1 , 2 , 3 )} #c5{color:#GGG} #c6{color:transparent} #c7{color:inherit}"
        "#in1{color:#112233} #in2{color:inherit} #fw{font-weight:bolder} #fw2{font-weight:600} #lh1{line-height:1.5;font-size:20px} #lh2{line-height:150%;font-size:20px} #lh3{line-height:normal}"
        "#ta{text-align:center} #td{text-decoration:underline overline} #tt{text-transform:uppercase} #ws{white-space:pre} #fl{float:left;display:inline} #ps{position:absolute;display:inline} #z{z-index:5;position:relative}"
        "#ov{overflow:scroll} #vis{visibility:hidden} #cur{cursor:pointer} #ct{content:\"x\"} #w1{width:100px;min-width:50px;max-width:200px;height:10px;min-height:5px;max-height:20px}"
        "#ls{letter-spacing:2px;word-spacing:3px} #ti{text-indent:1em} #va{vertical-align:super} #va2{vertical-align:10px} #va3{vertical-align:50%}"
        "#bc{border-color:red green blue} #bw{border-width:thin medium thick 4px;border-style:solid} #bs{border-style:solid dashed} #bt{border-top:1px solid red} #bcol{border-collapse:collapse;border-spacing:3px 5px}"
        "#cl{clip:rect(1px,2px,3px,4px)} #cl2{clip:auto} #fam{font-family:\"Times New Roman\",serif} #fam2{font-family:Courier,monospace} #fam3{font-family:cursive}"
        "</style></head><body><div id=u><span id=u1>1</span><span id=u2>2</span><span id=u3>3</span><span id=u4>4</span><span id=u5>5</span><span id=u6>6</span><span id=u7>7</span>"
        "<span id=pc>p</span><span id=neg>n</span><span id=auto>a</span><span id=big>b</span><span id=sm>s</span><span id=kw>k</span></div>"
        "<p id=c1>1</p><p id=c2>2</p><p id=c3>3</p><p id=c4>4</p><p id=c5>5</p><p id=c6>6</p><div style=\"color:#445566\"><p id=c7>7</p></div>"
        "<div style=\"color:#112233\" id=in1><p id=in2 style=\"color:inherit\">i</p></div><b id=fw>w</b><i id=fw2>w2</i><p id=lh1>l</p><p id=lh2>l</p><p id=lh3>l</p>"
        "<p id=ta>t</p><p id=td>t</p><p id=tt>t</p><p id=ws>t</p><span id=fl>f</span><span id=ps>p</span><span id=z>z</span><p id=ov>o</p><p id=vis>v</p><p id=cur>c</p><p id=w1>w</p><p id=ls>l</p>"
        "<p id=ti>t</p><span id=va>v</span><span id=va2>v</span><span id=va3>v</span><p id=bc>b</p><p id=bw>b</p><p id=bs>b</p><p id=bt>b</p><table id=bcol><tr><td>x</table><p id=cl>c</p><p id=cl2>c</p>"
        "<p id=fam>f</p><p id=fam2>f</p><p id=fam3>f</p></body></html>"));
    const cstyle *c;
    c = sty(&D, "u1"); CHECK(c && c->margin[3].v == PXV(96));
    c = sty(&D, "u2"); CHECK(c && c->margin[3].v == PXV(96));
    c = sty(&D, "u3"); CHECK(c && c->margin[3].v == PXV(96));
    c = sty(&D, "u4"); CHECK(c && c->margin[3].v == PXV(96));
    c = sty(&D, "u5"); CHECK(c && c->margin[3].v == PXV(96));
    c = sty(&D, "u6"); CHECK(c && c->margin[3].v == PXV(40));
    c = sty(&D, "u7"); CHECK(c && c->margin[3].v == PXV(20) * 1 / 1 * 1 / 1 && c->margin[3].v >= PXV(15) && c->margin[3].v <= PXV(21));
    c = sty(&D, "pc"); CHECK(c && c->width.t == LT_PCT && c->width.v == 50 * 64);
    c = sty(&D, "neg"); CHECK(c && c->margin[0].v == PXV(-5));
    c = sty(&D, "auto"); CHECK(c && c->margin[3].t == LT_AUTO && c->margin[1].t == LT_AUTO);
    c = sty(&D, "big"); CHECK(c && c->font_size == PXV(10) * 12 / 10);
    c = sty(&D, "sm"); CHECK(c && c->font_size == PXV(10) * 10 / 12);
    c = sty(&D, "kw"); CHECK(c && c->font_size == PXV(24));
    c = sty(&D, "c1"); CHECK(c && c->color == 0xffff0000u);
    c = sty(&D, "c2"); CHECK(c && c->color == 0xff00ff00u);
    c = sty(&D, "c3"); CHECK(c && c->color == 0xff800000u);
    c = sty(&D, "c4"); CHECK(c && c->color == 0xff010203u);
    c = sty(&D, "c5"); CHECK(c && c->color == 0xff000000u);
    c = sty(&D, "c6"); CHECK(c);
    c = sty(&D, "c7"); CHECK(c && c->color == 0xff445566u);
    c = sty(&D, "in2"); CHECK(c && c->color == 0xff112233u);
    c = sty(&D, "fw"); CHECK(c && c->font_weight == 700);
    c = sty(&D, "fw2"); CHECK(c && c->font_weight == 600);
    c = sty(&D, "lh1"); CHECK(c && c->line_height_num == 1);
    c = sty(&D, "lh2"); CHECK(c && c->line_height_num == 0 && c->line_height.v == PXV(30));
    c = sty(&D, "lh3"); CHECK(c && c->line_height.t == LT_AUTO);
    c = sty(&D, "ta"); CHECK(c && c->text_align == TA_CENTER);
    c = sty(&D, "td"); CHECK(c && c->text_decoration == (TD_UNDERLINE | TD_OVERLINE));
    c = sty(&D, "tt"); CHECK(c && c->text_transform == TT_UPPERCASE);
    c = sty(&D, "ws"); CHECK(c && c->white_space == WS_PRE);
    c = sty(&D, "fl"); CHECK(c && c->floatp == FL_LEFT && c->display == D_BLOCK);
    c = sty(&D, "ps"); CHECK(c && c->position == POS_ABSOLUTE && c->display == D_BLOCK);
    c = sty(&D, "z"); CHECK(c && c->z_index == 5 && !c->z_auto);
    c = sty(&D, "ov"); CHECK(c && c->overflow == OV_SCROLL);
    c = sty(&D, "vis"); CHECK(c && c->visibility == VIS_HIDDEN);
    c = sty(&D, "cur"); CHECK(c && c->cursor == CUR_POINTER);
    c = sty(&D, "w1"); CHECK(c && c->width.v == PXV(100) && c->min_w.v == PXV(50) && c->max_w.v == PXV(200) && c->height.v == PXV(10) && c->min_h.v == PXV(5) && c->max_h.v == PXV(20));
    c = sty(&D, "ls"); CHECK(c && c->letter_spacing == PXV(2) && c->word_spacing == PXV(3));
    c = sty(&D, "ti"); CHECK(c && c->text_indent.v == PXV(16));
    c = sty(&D, "va"); CHECK(c && c->valign == VA_SUPER);
    c = sty(&D, "va2"); CHECK(c && c->valign == VA_LENGTH && c->valign_len.v == PXV(10));
    c = sty(&D, "va3"); CHECK(c && c->valign == VA_LENGTH && c->valign_len.t == LT_PCT);
    c = sty(&D, "bc"); CHECK(c && c->border_c[0] == 0xffff0000u && c->border_c[1] == 0xff008000u && c->border_c[2] == 0xff0000ffu && c->border_c[3] == 0xff008000u);
    c = sty(&D, "bw"); CHECK(c && c->border_w[0] == PXV(1) && c->border_w[1] == PXV(3) && c->border_w[2] == PXV(5) && c->border_w[3] == PXV(4));
    c = sty(&D, "bt"); CHECK(c && c->border_style[0] == B_SOLID && c->border_w[0] == PXV(1) && c->border_c[0] == 0xffff0000u && c->border_style[2] == B_NONE);
    c = sty(&D, "bcol"); CHECK(c && c->border_collapse == 1 && c->spacing_h == PXV(3) && c->spacing_v == PXV(5));
    c = sty(&D, "cl"); CHECK(c && c->clip[0] == PXV(1) && c->clip[1] == PXV(2) && c->clip[2] == PXV(3) && c->clip[3] == PXV(4));
    c = sty(&D, "fam"); CHECK(c && c->font_family == FF_SERIF);
    c = sty(&D, "fam2"); CHECK(c && c->font_family == FF_MONO);
    c = sty(&D, "fam3"); CHECK(c && c->font_family == FF_CURSIVE);
    doc_close(&D);
}
static void t_css_html_attrs(void) {
    Doc D; CHECK(doc_open(&D,
        "<html><body bgcolor=\"#336699\" text=\"white\" link=\"#cc0000\" vlink=\"#00cc00\" leftmargin=\"20\" topmargin=\"30\">"
        "<font id=f size=5 color=red face=\"Arial\">f</font><font id=f2 size=\"+2\">g</font><a id=a href=x>a</a><div id=dc align=center>c</div><p id=pr align=right>r</p>"
        "<table id=t border=2 cellspacing=4 cellpadding=6 width=300 bgcolor=#ffeeee><tr><td id=td1 width=100 height=20 valign=top align=right nowrap bgcolor=#eeffee>x<td>y</table>"
        "<img id=im width=40 height=30 border=3 hspace=5 vspace=6 align=left><hr id=hr size=6 noshade width=50%><br id=br clear=all>"
        "<ul id=ul type=square><li id=li type=circle>l</ul><ol id=ol type=A start=3><li>x</ol><body id=b2 bgcolor=#fff>"
        "<basefont size=3><center id=ce>c</center><s id=st>s</s><u id=un>u</u><big id=bg>b</big><small id=sm>s</small><tt id=tt>t</tt><pre id=pre>p</pre></body></html>"));
    const cstyle *c;
    c = sty(&D, "f"); CHECK(c && c->color == 0xffff0000u && c->font_size == PXV(24) && c->font_family == FF_SANS);
    c = sty(&D, "f2"); CHECK(c && c->font_size == PXV(24));
    c = sty(&D, "a"); CHECK(c && c->color == 0xffcc0000u);
    c = sty(&D, "dc"); CHECK(c && c->text_align == TA_WCENTER);
    c = sty(&D, "pr"); CHECK(c && c->text_align == TA_RIGHT);
    c = sty(&D, "t"); CHECK(c && c->border_style[0] == B_OUTSET && c->border_w[0] == PXV(2) && c->spacing_h == PXV(4) && c->bg_color == 0xffffeeeeu && c->width.v == PXV(300));
    c = sty(&D, "td1"); CHECK(c && c->padding[0].v == PXV(6) && c->border_style[0] == B_INSET && c->border_w[0] == PXV(1) && c->width.v == PXV(100) && c->height.v == PXV(20) && c->valign == VA_TOP && c->text_align == TA_RIGHT && c->white_space == WS_NOWRAP && c->bg_color == 0xffeeffeeu);
    c = sty(&D, "im"); CHECK(c && c->width.v == PXV(40) && c->height.v == PXV(30) && c->floatp == FL_LEFT && c->margin[3].v == PXV(5) && c->margin[0].v == PXV(6) && c->border_w[0] == PXV(3));
    c = sty(&D, "hr"); CHECK(c && c->height.v == PXV(4) && c->width.t == LT_PCT);
    c = sty(&D, "br"); CHECK(c && c->clear == CL_BOTH);
    c = sty(&D, "ul"); CHECK(c && c->list_type == LS_SQUARE);
    c = sty(&D, "li"); CHECK(c && c->list_type == LS_CIRCLE);
    c = sty(&D, "ol"); CHECK(c && c->list_type == LS_UPPER_LATIN);
    c = sty(&D, "ce"); CHECK(c && c->text_align == TA_WCENTER && c->display == D_BLOCK);
    c = sty(&D, "st"); CHECK(c && (c->text_decoration & TD_LINE_THROUGH));
    c = sty(&D, "un"); CHECK(c && (c->text_decoration & TD_UNDERLINE));
    c = sty(&D, "bg"); CHECK(c && c->font_size > PXV(16));
    c = sty(&D, "sm"); CHECK(c && c->font_size < PXV(16));
    c = sty(&D, "tt"); CHECK(c && c->font_family == FF_MONO);
    c = sty(&D, "pre"); CHECK(c && c->white_space == WS_PRE && c->font_family == FF_MONO);
    doc_close(&D);
}

typedef struct { const char *ref; size_t pos; int ok; int bad; char name[128]; } Cmp;
static void cmp_rect(void *ctx, uint32_t idx, uint32_t node, const char *tag, double x, double y, double w, double h) {
    Cmp *c = ctx; (void)node; (void)idx;
    if (!strcmp(tag, "head") || !strcmp(tag, "title") || !strcmp(tag, "meta") || !strcmp(tag, "link") || !strcmp(tag, "style") || !strcmp(tag, "script") || !strcmp(tag, "base") || !strcmp(tag, "br") || !strcmp(tag, "wbr")) {
        const char *p = c->ref + c->pos; const char *e = strchr(p, '\n'); c->pos = e ? (size_t)(e + 1 - c->ref) : strlen(c->ref); return;
    }
    const char *p = c->ref + c->pos; const char *e = strchr(p, '\n'); if (!e) { c->bad++; return; }
    unsigned ri; char rt[64]; double rx, ry, rw, rh;
    if (sscanf(p, "%u %63s %lf %lf %lf %lf", &ri, rt, &rx, &ry, &rw, &rh) != 6) { c->bad++; c->pos = (size_t)(e + 1 - c->ref); return; }
    c->pos = (size_t)(e + 1 - c->ref);
    int ok = !strcmp(rt, tag) && fabs(rx - x) <= 1.0 && fabs(ry - y) <= 1.0 && fabs(rw - w) <= 1.0 && fabs(rh - h) <= 1.0;
    if (ok) c->ok++; else { c->bad++; fprintf(stderr, "layout mismatch %s #%u %s: mine %.2f %.2f %.2f %.2f ref %.2f %.2f %.2f %.2f\n", c->name, ri, tag, x, y, w, h, rx, ry, rw, rh); }
}
static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return 0; } size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}
static void t_layout_golden(void) {
    char *man = slurp("tests/layout/MANIFEST"); CHECK(man != 0); if (!man) return;
    for (char *line = strtok(man, "\n"); line; line = strtok(0, "\n")) {
        char hp[256], rp[256]; snprintf(hp, sizeof hp, "tests/layout/%s.html", line); snprintf(rp, sizeof rp, "tests/layout/%s.ref", line);
        char *html = slurp(hp), *ref = slurp(rp); CHECK(html && ref); if (!html || !ref) { free(html); free(ref); continue; }
        int vw = 800, vh = 600; const char *body = ref; if (!strncmp(ref, "#vp ", 4)) { sscanf(ref + 4, "%d %d", &vw, &vh); body = strchr(ref, '\n') + 1; }
        Doc D; CHECK(doc_open(&D, html));
        layout L; lb_init(&L, &D.d, &D.s, 0); CHECK(lb_build(&L)); CHECK(lb_layout(&L, vw * 64, vh * 64));
        Cmp c; memset(&c, 0, sizeof c); c.ref = body; snprintf(c.name, sizeof c.name, "%s", line);
        lb_element_rects(&L, cmp_rect, &c);
        CHECK(c.bad == 0); CHECK(c.ok > 0);
        lb_free(&L); doc_close(&D); free(html); free(ref);
    }
    free(man);
}
void t_style_new(void) { t_css_cascade(); t_css_values(); t_css_html_attrs(); }
void t_layout_new(void) { t_layout_golden(); }

static uint32_t crc32_rgba(const uint8_t *p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i += 4) for (int k = 0; k < 4; k++) { uint8_t v = (k < 3 && p[i + 3] == 0) ? 0 : p[i + k]; c ^= v; for (int b = 0; b < 8; b++) c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0); }
    return c ^ 0xffffffffu;
}
static void t_images(void) {
    char *man = slurp("tests/img/MANIFEST"); CHECK(man != 0); if (!man) return;
    for (char *line = strtok(man, "\n"); line; line = strtok(0, "\n")) {
        char nm[128], path[256]; unsigned w, h, nf; unsigned long crc; if (sscanf(line, "%127s %u %u %u %lu", nm, &w, &h, &nf, &crc) != 5) { CHECK(0); continue; }
        snprintf(path, sizeof path, "tests/img/%s", nm); FILE *f = fopen(path, "rb"); CHECK(f != 0); if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc((size_t)n); CHECK(fread(b, 1, (size_t)n, f) == (size_t)n); fclose(f);
        uint32_t sw, sh; CHECK(img_size(b, (uint32_t)n, &sw, &sh) && sw == w && sh == h);
        image im; CHECK(img_decode(&im, b, (uint32_t)n)); CHECK(im.w == w && im.h == h && im.nframes == nf);
        if (im.px) CHECK(crc32_rgba(im.px, (size_t)w * h * 4 * nf) == (uint32_t)crc);
        img_free(&im);
        for (long cut = 1; cut < n; cut += n / 17 + 1) { image t; if (img_decode(&t, b, (uint32_t)cut)) img_free(&t); }
        uint32_t seed = 12345; for (int it = 0; it < 40; it++) { uint8_t *m = malloc((size_t)n); memcpy(m, b, (size_t)n); for (int k = 0; k < 3; k++) { seed = seed * 1103515245u + 12345u; m[(seed >> 8) % (uint32_t)n] ^= (uint8_t)(1u << (seed & 7)); } image t; if (img_decode(&t, m, (uint32_t)n)) img_free(&t); free(m); }
        free(b); CHECK(1);
    }
    free(man);
    image t; CHECK(!img_decode(&t, (const uint8_t *)"nonsense", 8)); CHECK(!img_decode(&t, (const uint8_t *)"", 0));
}
void t_image_new(void) { t_images(); }

static int cs_conv(const char *in, size_t n, const char *http, const char *expect, const char *expname) {
    strbuf o; strbuf_init(&o, MEM_PARSE); char used[32] = ""; int ok = charset_decode_page((const uint8_t *)in, (uint32_t)n, http, &o, used);
    int r = ok && !strcmp(strbuf_cstr(&o), expect) && (!expname || !strcmp(used, expname)); strbuf_free(&o); return r;
}
static void t_charsets(void) {
    CHECK(cs_conv("a\xe4\xf6", 3, 0, "a\xc3\xa4\xc3\xb6", "windows-1252"));
    CHECK(cs_conv("a\xc3\xa4", 3, 0, "a\xc3\xa4", "UTF-8"));
    CHECK(cs_conv("\xef\xbb\xbfx", 4, "iso-8859-2", "x", "UTF-8"));
    CHECK(cs_conv("\xb1", 1, "iso-8859-2", "\xc4\x85", "ISO-8859-2"));
    CHECK(cs_conv("\xe0\xe1", 2, "windows-1251", "\xd0\xb0\xd0\xb1", "windows-1251"));
    CHECK(cs_conv("\xc1", 1, "koi8-r", "\xd0\xb0", "KOI8-R"));
    CHECK(cs_conv("\x80\x93", 2, "windows-1252", "\xe2\x82\xac\xe2\x80\x9c", 0));
    CHECK(cs_conv("<meta charset=\"iso-8859-7\">\xe1", 28, 0, "<meta charset=\"iso-8859-7\">\xce\xb1", "ISO-8859-7"));
    CHECK(cs_conv("<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=windows-1251\">\xe0", strlen("<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=windows-1251\">") + 1, 0, "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=windows-1251\">\xd0\xb0", "windows-1251"));
    CHECK(cs_conv("x\xe4", 2, "unknown-charset", "x\xc3\xa4", "windows-1252"));
    CHECK(cs_conv("\xff\xfe" "A\0", 4, 0, "A", "UTF-16LE"));
    CHECK(charset_known("ISO-8859-15") && charset_known("latin1") && !charset_known("x-unbekannt"));
}
void t_charset_new(void) { t_charsets(); }
