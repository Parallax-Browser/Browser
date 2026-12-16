#define _POSIX_C_SOURCE 200809L
#include "jsdom.h"
#include "../js/es3_int.h"
#include "../media/media.h"
#include "../style/style.h"
#include "../style/props.h"
#include "../parse/tree.h"
#include "../net/url.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NPROPS(X) X(nodeType) X(nodeName) X(nodeValue) X(parentNode) X(childNodes) X(firstChild) X(lastChild) X(previousSibling) X(nextSibling) X(ownerDocument) X(attributes) \
 X(tagName) X(innerHTML) X(outerHTML) X(innerText) X(outerText) X(textContent) X(style) X(offsetWidth) X(offsetHeight) X(offsetLeft) X(offsetTop) X(offsetParent) X(clientWidth) X(clientHeight) \
 X(clientLeft) X(clientTop) X(paused) X(ended) X(currentTime) X(duration) X(volume) X(muted) X(loop) X(videoWidth) X(videoHeight) X(scrollWidth) X(scrollHeight) X(scrollTop) X(scrollLeft) X(value) X(checked) X(selected) X(selectedIndex) X(options) X(length) X(form) X(elements) X(type) X(data) \
 X(documentElement) X(body) X(head) X(title) X(cookie) X(referrer) X(URL) X(domain) X(forms) X(images) X(links) X(anchors) X(applets) X(embeds) X(all) X(location) X(readyState) X(defaultView) X(compatMode) X(doctype) \
 X(implementation) X(localName) X(classList) X(dataset) X(firstElementChild) X(lastElementChild) X(nextElementSibling) X(previousElementSibling) X(childElementCount) X(namespaceURI) X(content) X(lastModified) X(characterSet) X(charset) X(rows) X(cells) X(tBodies) X(tHead) X(tFoot) X(caption) X(rowIndex) X(cellIndex) X(sectionRowIndex) X(defaultValue) X(defaultChecked) \
 X(text) X(activeElement) X(parentElement) X(children) X(className) X(id) X(htmlFor) X(name) X(specified) X(frames) X(contentDocument) X(contentWindow) X(complete) X(naturalWidth) X(naturalHeight) \
 X(nodeTypeX) X(index) X(label) X(defaultSelected) X(cssText) X(cssFloat) X(styleFloat) X(currentStyle) X(compareDocumentPosition) X(plugins) X(selection) X(designMode) X(dir) X(lang)
enum { JP_NONE,
#define X(n) JP_##n,
NPROPS(X)
#undef X
JP_COUNT };
static const char *const jp_names[] = { "",
#define X(n) #n,
NPROPS(X)
#undef X
};
static const struct { const char *js, *attr; char kind; } reflect[] = {
 {"title","title",'S'},{"lang","lang",'S'},{"dir","dir",'S'},{"accessKey","accesskey",'S'},{"tabIndex","tabindex",'I'},{"href","href",'U'},{"src","src",'U'},{"alt","alt",'S'},
 {"action","action",'U'},{"method","method",'S'},{"target","target",'S'},{"rel","rel",'S'},{"rev","rev",'S'},{"hreflang","hreflang",'S'},{"media","media",'S'},{"longDesc","longdesc",'U'},
 {"useMap","usemap",'S'},{"align","align",'S'},{"bgColor","bgcolor",'S'},{"background","background",'S'},{"color","color",'S'},{"face","face",'S'},{"size","size",'S'},{"width","width",'S'},
 {"height","height",'S'},{"vspace","vspace",'I'},{"hspace","hspace",'I'},{"border","border",'S'},{"cellSpacing","cellspacing",'S'},{"cellPadding","cellpadding",'S'},{"colSpan","colspan",'I'},
 {"rowSpan","rowspan",'I'},{"vAlign","valign",'S'},{"ch","char",'S'},{"chOff","charoff",'S'},{"abbr","abbr",'S'},{"axis","axis",'S'},{"headers","headers",'S'},{"scope","scope",'S'},
 {"summary","summary",'S'},{"frame","frame",'S'},{"rules","rules",'S'},{"clear","clear",'S'},{"compact","compact",'B'},{"noShade","noshade",'B'},{"noWrap","nowrap",'B'},{"noHref","nohref",'B'},
 {"disabled","disabled",'B'},{"readOnly","readonly",'B'},{"multiple","multiple",'B'},{"maxLength","maxlength",'I'},{"rows","rows",'I'},{"cols","cols",'I'},{"httpEquiv","http-equiv",'S'},
 {"content","content",'S'},{"link","link",'S'},{"vLink","vlink",'S'},{"aLink","alink",'S'},{"span","span",'I'},{"start","start",'I'},{"version","version",'S'},{"code","code",'S'},
 {"codeBase","codebase",'U'},{"archive","archive",'S'},{"object","object",'S'},{"data","data",'U'},{"declare","declare",'B'},{"standby","standby",'S'},{"valueType","valuetype",'S'},
 {"scrolling","scrolling",'S'},{"frameBorder","frameborder",'S'},{"marginHeight","marginheight",'S'},{"marginWidth","marginwidth",'S'},{"noResize","noresize",'B'},{"isMap","ismap",'B'},
 {"shape","shape",'S'},{"coords","coords",'S'},{"accept","accept",'S'},{"acceptCharset","accept-charset",'S'},{"enctype","enctype",'S'},{"cite","cite",'U'},{"dateTime","datetime",'S'},
 {"defer","defer",'B'},{"event","event",'S'},{"profile","profile",'S'},{"text","text",'S'},{"nohref","nohref",'B'},{"hidden","hidden",'B'},{"compactX","compact",'B'},
 {"charset","charset",'S'},{"htmlFor","for",'S'},{"className","class",'S'},{"id","id",'S'},{"name","name",'S'},{"type","type",'S'},{"label","label",'S'},{"prompt","prompt",'S'},
 {"valign","valign",'S'},{"trueSpeed","truespeed",'B'},{"direction","direction",'S'},{"behavior","behavior",'S'},{"scrollAmount","scrollamount",'I'},{"scrollDelay","scrolldelay",'I'},{"loop","loop",'I'},
 {"vLinkX","vlink",'S'},{"accessKeyX","accesskey",'S'},
};
#define NREFLECT ((int)(sizeof reflect / sizeof *reflect))

jstr *jsx_s(jsctx *X, const char *s) {
    size_t n = strlen(s); const char *z = memchr(s, 0xC0, n);
    if (!z || !memchr(z, 0x80, n - (size_t)(z - s))) return js_str_utf8(X->J, s, (uint32_t)n);
    char *b = malloc(n + 1); if (!b) return 0; size_t o = 0;
    for (size_t i = 0; i < n; i++) { if ((unsigned char)s[i] == 0xC0 && (unsigned char)s[i + 1] == 0x80) { b[o++] = 0; i++; } else b[o++] = s[i]; }
    jstr *r = js_str_utf8(X->J, b, (uint32_t)o); free(b); return r;
}
char *jsx_tostr(jsctx *X, jv v, uint32_t *len) {
    jstr *s; if (js_to_string(X->J, v, &s)) return 0;
    uint32_t nul = 0; for (uint32_t i = 0; i < s->len; i++) nul += !s->s[i];
    uint32_t n = js_str_to_utf8(s, 0, 0); char *b = malloc((size_t)n + nul + 1); if (!b) return 0; js_str_to_utf8(s, b, n + 1);
    if (nul) { uint32_t w = n + nul; b[w] = 0; for (uint32_t r = n; r-- > 0;) { if (b[r]) b[--w] = b[r]; else { b[--w] = (char)0x80; b[--w] = (char)0xC0; } } n += nul; }
    b[n] = 0; if (len) *len = n; return b;
}
static jv jvs(jsctx *X, const char *s) { jstr *r = jsx_s(X, s ? s : ""); return r ? jv_fromstr(r) : JV_UNDEF; }
static jv jvn(double d) { return jv_num(d); }
static uint32_t key_slot(const jsctx *X, const jstr *key) { uint32_t h = (uint32_t)(((uintptr_t)key >> 4) * 2654435761u); return (h ^ h >> 16) & (X->hcap - 1); }
static uint32_t prop_entry(jsctx *X, jstr *key) {
    if (!X->hcap) return UINT32_MAX; uint32_t k = key_slot(X, key);
    while (X->hash[k].key) { if (X->hash[k].key == key) return k; k = (k + 1) & (X->hcap - 1); }
    return UINT32_MAX;
}
static int prop_code(jsctx *X, jstr *key) { uint32_t e = prop_entry(X, key); return e == UINT32_MAX ? 0 : X->hash[e].code; }
static void hash_add(jsctx *X, jstr *key, int code) {
    uint32_t k = key_slot(X, key);
    while (X->hash[k].key) { if (X->hash[k].key == key) return; k = (k + 1) & (X->hcap - 1); }
    X->hash[k].key = key; X->hash[k].code = code; X->hash[k].unrefl = 0;
}
static void init_props(jsctx *X) {
    X->hcap = 1024; X->hash = calloc(X->hcap, sizeof *X->hash);
    X->natoms = (uint32_t)(JP_COUNT + NREFLECT); X->atoms = calloc(X->natoms, sizeof *X->atoms);
    for (int i = 1; i < JP_COUNT; i++) { X->atoms[i] = js_intern_cstr(X->J, jp_names[i]); hash_add(X, X->atoms[i], i); }
    for (int i = 0; i < NREFLECT; i++) { jstr *s = js_intern_cstr(X->J, reflect[i].js); X->atoms[JP_COUNT + i] = s; hash_add(X, s, 1000 + i); }
}
void jsx_unreflect(jsctx *X, jstr *key, const char *tag) {
    uint32_t e = prop_entry(X, key); if (e == UINT32_MAX) return;
    jsx_unrefl *u = vec_push(&X->unrefl, sizeof *u); if (!u) return;
    u->key = key; snprintf(u->tag, sizeof u->tag, "%s", tag);
    u->atom = tag[0] ? atom_intern(&X->d->names, tag, (uint32_t)strlen(tag)) : 0;
    u->next = X->hash[e].unrefl; X->hash[e].unrefl = X->unrefl.len;
}
static int global_reflect(int ri) {
    static signed char known[NREFLECT];
    if (ri < 0 || ri >= NREFLECT) return 1;
    if (!known[ri]) {
        static const char *const g[] = { "title", "lang", "dir", "accessKey", "tabIndex", "hidden", "className", "id" };
        known[ri] = -1; for (size_t i = 0; i < sizeof g / sizeof *g; i++) if (!strcmp(reflect[ri].js, g[i])) known[ri] = 1;
    }
    return known[ri] > 0;
}
static int html_element_name(const char *nm) {
    static const char *const known[] = { "a", "abbr", "acronym", "address", "applet", "area", "article", "aside", "audio", "b", "base", "basefont", "bdi", "bdo", "big", "blockquote", "body", "br", "button", "canvas", "caption", "center", "cite", "code", "col", "colgroup", "data", "datalist", "dd", "del", "details", "dfn", "dialog", "dir", "div", "dl", "dt", "em", "embed", "fieldset", "figcaption", "figure", "font", "footer", "form", "frame", "frameset", "h1", "h2", "h3", "h4", "h5", "h6", "head", "header", "hgroup", "hr", "html", "i", "iframe", "img", "input", "ins", "kbd", "label", "legend", "li", "link", "listing", "main", "map", "mark", "marquee", "menu", "meta", "meter", "nav", "nobr", "noembed", "noframes", "noscript", "object", "ol", "optgroup", "option", "output", "p", "param", "picture", "plaintext", "pre", "progress", "q", "rb", "rp", "rt", "rtc", "ruby", "s", "samp", "script", "search", "section", "select", "slot", "small", "source", "span", "strike", "strong", "style", "sub", "summary", "sup", "table", "tbody", "td", "template", "textarea", "tfoot", "th", "thead", "time", "title", "tr", "track", "tt", "u", "ul", "var", "video", "wbr", "xmp" };
    size_t lo = 0, hi = sizeof known / sizeof *known;
    while (lo < hi) { size_t m = (lo + hi) / 2; int c = strcmp(nm, known[m]); if (!c) return 1; if (c < 0) hi = m; else lo = m + 1; }
    return 0;
}
static int tag_specific(int c) {
    switch (c) {
    case JP_paused: case JP_ended: case JP_currentTime: case JP_duration: case JP_volume: case JP_muted: case JP_loop: case JP_videoWidth: case JP_videoHeight:
    case JP_value: case JP_checked: case JP_selected: case JP_selectedIndex: case JP_options: case JP_length: case JP_form: case JP_elements: case JP_type:
    case JP_content: case JP_charset: case JP_rows: case JP_cells: case JP_tBodies: case JP_tHead: case JP_tFoot: case JP_caption: case JP_rowIndex: case JP_cellIndex:
    case JP_sectionRowIndex: case JP_defaultValue: case JP_defaultChecked: case JP_text: case JP_htmlFor: case JP_name: case JP_complete: case JP_naturalWidth:
    case JP_naturalHeight: case JP_index: case JP_label: case JP_defaultSelected: case JP_contentDocument: case JP_contentWindow: return 1;
    }
    return 0;
}
static int prop_code_at(jsctx *X, jstr *key, dom_node_type k, uint32_t n) {
    uint32_t e = prop_entry(X, key); if (e == UINT32_MAX) return 0;
    int c = X->hash[e].code;
    if (k == DOM_ELEMENT && (c >= 1000 ? !global_reflect(c - 1000) : tag_specific(c))) { const char *nm = dom_node_name(X->d, n); if (nm && (strchr(nm, '-') || (dom_element_ns(X->d, n) == 0 && !html_element_name(nm)))) return 0; }
    if (!c || k != DOM_ELEMENT || !X->hash[e].unrefl) return c;
    const jsx_unrefl *u = (const void *)X->unrefl.data; uint32_t at = dom_node_atom(X->d, n);
    for (uint32_t i = X->hash[e].unrefl; i; i = u[i - 1].next) if (!u[i - 1].tag[0] || u[i - 1].atom == at) return 0;
    return c;
}
static char *keystr(jstr *k, char *buf, size_t cap) { uint32_t n = js_str_to_utf8(k, buf, (uint32_t)cap - 1); if (n >= cap) n = (uint32_t)cap - 1; buf[n] = 0; return buf; }

static const jhost h_node, h_list, h_style;
enum { IF_NODE, IF_ELEMENT, IF_HTMLELEMENT, IF_DOCUMENT, IF_HTMLDOCUMENT, IF_CHARACTERDATA, IF_TEXT, IF_COMMENT, IF_FRAGMENT, IF_SVGELEMENT, IF_FIRST_TAG };
enum { TI_Unknown, TI_Media, TI_Anchor, TI_Area, TI_Audio, TI_Base, TI_Body, TI_BR, TI_Button, TI_Canvas, TI_Data, TI_DataList, TI_Details, TI_Dialog, TI_Directory, TI_Div, TI_DList, TI_Embed, TI_FieldSet, TI_Font, TI_Form, TI_Frame, TI_FrameSet, TI_Heading, TI_Head, TI_HR, TI_Html, TI_IFrame, TI_Image, TI_Input, TI_Label, TI_Legend, TI_LI, TI_Link, TI_Map, TI_Marquee, TI_Menu, TI_Meta, TI_Meter, TI_Mod, TI_Object, TI_OList, TI_OptGroup, TI_Option, TI_Output, TI_Paragraph, TI_Param, TI_Picture, TI_Pre, TI_Progress, TI_Quote, TI_Script, TI_Select, TI_Slot, TI_Source, TI_Span, TI_Style, TI_Table, TI_TableCaption, TI_TableCell, TI_TableCol, TI_TableRow, TI_TableSection, TI_Template, TI_TextArea, TI_Time, TI_Title, TI_Track, TI_UList, TI_Video, TI_COUNT };
static const char *const tag_iface_names[TI_COUNT] = { "HTMLUnknownElement", "HTMLMediaElement", "HTMLAnchorElement", "HTMLAreaElement", "HTMLAudioElement", "HTMLBaseElement", "HTMLBodyElement", "HTMLBRElement", "HTMLButtonElement", "HTMLCanvasElement", "HTMLDataElement", "HTMLDataListElement", "HTMLDetailsElement", "HTMLDialogElement", "HTMLDirectoryElement", "HTMLDivElement", "HTMLDListElement", "HTMLEmbedElement", "HTMLFieldSetElement", "HTMLFontElement", "HTMLFormElement", "HTMLFrameElement", "HTMLFrameSetElement", "HTMLHeadingElement", "HTMLHeadElement", "HTMLHRElement", "HTMLHtmlElement", "HTMLIFrameElement", "HTMLImageElement", "HTMLInputElement", "HTMLLabelElement", "HTMLLegendElement", "HTMLLIElement", "HTMLLinkElement", "HTMLMapElement", "HTMLMarqueeElement", "HTMLMenuElement", "HTMLMetaElement", "HTMLMeterElement", "HTMLModElement", "HTMLObjectElement", "HTMLOListElement", "HTMLOptGroupElement", "HTMLOptionElement", "HTMLOutputElement", "HTMLParagraphElement", "HTMLParamElement", "HTMLPictureElement", "HTMLPreElement", "HTMLProgressElement", "HTMLQuoteElement", "HTMLScriptElement", "HTMLSelectElement", "HTMLSlotElement", "HTMLSourceElement", "HTMLSpanElement", "HTMLStyleElement", "HTMLTableElement", "HTMLTableCaptionElement", "HTMLTableCellElement", "HTMLTableColElement", "HTMLTableRowElement", "HTMLTableSectionElement", "HTMLTemplateElement", "HTMLTextAreaElement", "HTMLTimeElement", "HTMLTitleElement", "HTMLTrackElement", "HTMLUListElement", "HTMLVideoElement" };
static const struct { const char *tag; uint8_t ti; } tag_iface_map[] = {
    { "a", TI_Anchor }, { "area", TI_Area }, { "audio", TI_Audio }, { "base", TI_Base }, { "blockquote", TI_Quote }, { "body", TI_Body }, { "br", TI_BR }, { "button", TI_Button }, { "canvas", TI_Canvas }, { "caption", TI_TableCaption }, { "col", TI_TableCol }, { "colgroup", TI_TableCol }, { "data", TI_Data }, { "datalist", TI_DataList }, { "del", TI_Mod }, { "details", TI_Details }, { "dialog", TI_Dialog }, { "dir", TI_Directory }, { "div", TI_Div }, { "dl", TI_DList }, { "embed", TI_Embed }, { "fieldset", TI_FieldSet }, { "font", TI_Font }, { "form", TI_Form }, { "frame", TI_Frame }, { "frameset", TI_FrameSet }, { "h1", TI_Heading }, { "h2", TI_Heading }, { "h3", TI_Heading }, { "h4", TI_Heading }, { "h5", TI_Heading }, { "h6", TI_Heading }, { "head", TI_Head }, { "hr", TI_HR }, { "html", TI_Html }, { "iframe", TI_IFrame }, { "img", TI_Image }, { "input", TI_Input }, { "ins", TI_Mod }, { "label", TI_Label }, { "legend", TI_Legend }, { "li", TI_LI }, { "link", TI_Link }, { "listing", TI_Pre }, { "map", TI_Map }, { "marquee", TI_Marquee }, { "menu", TI_Menu }, { "meta", TI_Meta }, { "meter", TI_Meter }, { "object", TI_Object }, { "ol", TI_OList }, { "optgroup", TI_OptGroup }, { "option", TI_Option }, { "output", TI_Output }, { "p", TI_Paragraph }, { "param", TI_Param }, { "picture", TI_Picture }, { "pre", TI_Pre }, { "progress", TI_Progress }, { "q", TI_Quote }, { "script", TI_Script }, { "select", TI_Select }, { "slot", TI_Slot }, { "source", TI_Source }, { "span", TI_Span }, { "style", TI_Style }, { "table", TI_Table }, { "tbody", TI_TableSection }, { "td", TI_TableCell }, { "template", TI_Template }, { "textarea", TI_TextArea }, { "tfoot", TI_TableSection }, { "th", TI_TableCell }, { "thead", TI_TableSection }, { "time", TI_Time }, { "title", TI_Title }, { "tr", TI_TableRow }, { "track", TI_Track }, { "ul", TI_UList }, { "video", TI_Video }, { "xmp", TI_Pre } };
static int tag_iface(const char *nm) {
    if (!nm || strchr(nm, '-')) return -1;
    size_t lo = 0, hi = sizeof tag_iface_map / sizeof *tag_iface_map;
    while (lo < hi) { size_t m = (lo + hi) / 2; int c = strcmp(nm, tag_iface_map[m].tag); if (!c) return tag_iface_map[m].ti; if (c < 0) hi = m; else lo = m + 1; }
    return html_element_name(nm) ? -1 : TI_Unknown;
}
static jobj *proto_for(jsctx *X, uint32_t node) {
    int k = dom_node_kind(X->d, node);
    if (k == DOM_TEXT && X->iface[IF_TEXT]) return X->iface[IF_TEXT];
    if (k == DOM_COMMENT && X->iface[IF_COMMENT]) return X->iface[IF_COMMENT];
    if (k == DOM_DOCUMENT_FRAGMENT && X->iface[IF_FRAGMENT]) return X->iface[IF_FRAGMENT];
    if (k == DOM_ELEMENT && dom_element_ns(X->d, node) == DOM_NS_SVG && X->iface[IF_SVGELEMENT]) return X->iface[IF_SVGELEMENT];
    if (k == DOM_ELEMENT) { int ti = tag_iface(dom_node_name(X->d, node)); if (ti >= 0 && X->iface[IF_FIRST_TAG + ti]) return X->iface[IF_FIRST_TAG + ti]; return X->iface[IF_HTMLELEMENT] ? X->iface[IF_HTMLELEMENT] : X->proto_node; }
    if (node == dom_document_node(X->d) && X->iface[IF_HTMLDOCUMENT]) return X->iface[IF_HTMLDOCUMENT];
    return X->proto_node;
}
static int m_illegal(JS *J, jv thisv, int argc, jv *argv, jv *ret) { (void)thisv; (void)argc; (void)argv; (void)ret; return js_throw(J, -1, "%s", "TypeError: Illegal constructor"); }
static jobj *iface(jsctx *X, jobj *global, const char *name, jobj *proto) {
    jobj *f = js_define_native(X->J, global, name, m_illegal, 0); if (!f) return 0; f->ext = 1;
    js_define_cstr(X->J, f, "prototype", jv_fromobj(proto), PF_DONTENUM); js_define_cstr(X->J, proto, "constructor", jv_fromobj(f), PF_DONTENUM); return f;
}
void jsx_init_interfaces(jsctx *X, jobj *global) {
    JS *J = X->J;
    X->iface[IF_NODE] = X->proto_node; X->iface[IF_ELEMENT] = js_obj_new(J, X->proto_node, C_OBJECT); X->iface[IF_HTMLELEMENT] = js_obj_new(J, X->iface[IF_ELEMENT], C_OBJECT);
    X->iface[IF_DOCUMENT] = js_obj_new(J, X->proto_node, C_OBJECT); X->iface[IF_HTMLDOCUMENT] = js_obj_new(J, X->iface[IF_DOCUMENT], C_OBJECT);
    X->iface[IF_CHARACTERDATA] = js_obj_new(J, X->proto_node, C_OBJECT); X->iface[IF_TEXT] = js_obj_new(J, X->iface[IF_CHARACTERDATA], C_OBJECT); X->iface[IF_COMMENT] = js_obj_new(J, X->iface[IF_CHARACTERDATA], C_OBJECT);
    X->iface[IF_FRAGMENT] = js_obj_new(J, X->proto_node, C_OBJECT); X->iface[IF_SVGELEMENT] = js_obj_new(J, X->iface[IF_ELEMENT], C_OBJECT);
    X->iface[IF_FIRST_TAG + TI_Media] = js_obj_new(J, X->iface[IF_HTMLELEMENT], C_OBJECT);
    for (int i = 0; i < TI_COUNT; i++) if (i != TI_Media) X->iface[IF_FIRST_TAG + i] = js_obj_new(J, X->iface[i == TI_Audio || i == TI_Video ? IF_FIRST_TAG + TI_Media : IF_HTMLELEMENT], C_OBJECT);
    static const char *base[IF_FIRST_TAG] = { "Node", "Element", "HTMLElement", "Document", "HTMLDocument", "CharacterData", "Text", "Comment", "DocumentFragment", "SVGElement" };
    for (int i = 0; i < IF_FIRST_TAG; i++) { jobj *f = iface(X, global, base[i], X->iface[i]);
        if (f && i == IF_NODE) { static const char *c[] = { "ELEMENT_NODE", "ATTRIBUTE_NODE", "TEXT_NODE", "CDATA_SECTION_NODE", "ENTITY_REFERENCE_NODE", "ENTITY_NODE", "PROCESSING_INSTRUCTION_NODE", "COMMENT_NODE", "DOCUMENT_NODE", "DOCUMENT_TYPE_NODE", "DOCUMENT_FRAGMENT_NODE" };
            for (int k = 0; k < 11; k++) { js_define_cstr(J, f, c[k], jv_num(k + 1), PF_DONTENUM); js_define_cstr(J, X->proto_node, c[k], jv_num(k + 1), PF_DONTENUM); } } }
    for (int i = 0; i < TI_COUNT; i++) iface(X, global, tag_iface_names[i], X->iface[IF_FIRST_TAG + i]);
}
static void media_methods(jsctx *X, jobj *o, uint32_t node);
static int is_canvas(jsctx *X, uint32_t n) { return dom_node_kind(X->d, n) == DOM_ELEMENT && !strcmp(dom_node_name(X->d, n), "canvas"); }
jobj *jsx_wrap(jsctx *X, uint32_t node) {
    if (!node) return 0;
    if (node >= X->nwrap) { uint32_t nn = node + 256 + X->nwrap; jobj **w = realloc(X->wrap, (size_t)nn * sizeof *w); if (!w) return 0; memset(w + X->nwrap, 0, (size_t)(nn - X->nwrap) * sizeof *w); X->wrap = w; X->nwrap = nn; }
    if (X->wrap[node]) return X->wrap[node];
    jobj *o = js_obj_new(X->J, proto_for(X, node), C_HOST); if (!o) return 0; o->host = &h_node; o->hdata = (void *)(uintptr_t)node; X->wrap[node] = o; media_methods(X, o, node);
    if (is_canvas(X, node)) jsx_canvas_methods(X, o);
    return o;
}
uint32_t jsx_node_of(jsctx *X, jv v) {
    if (!jv_isobj(v)) return 0; jobj *o = jv_obj(v); (void)X; return o->host == &h_node ? (uint32_t)(uintptr_t)o->hdata : 0;
}
static jv W(jsctx *X, uint32_t node) { jobj *o = jsx_wrap(X, node); return o ? jv_fromobj(o) : JV_NULL; }
static uint32_t NODE(jobj *o) { return (uint32_t)(uintptr_t)o->hdata; }
static jsctx *CTX(JS *J) { return (jsctx *)J->user; }
static int is_el(jsctx *X, uint32_t n) { return dom_node_kind(X->d, n) == DOM_ELEMENT; }
static uint32_t tag_of(jsctx *X, uint32_t n) { return is_el(X, n) ? dom_node_atom(X->d, n) : 0; }
static const char *attr(jsctx *X, uint32_t n, const char *name) { return is_el(X, n) ? dom_get_attribute(X->d, n, name) : 0; }
int jsx_err_dom(JS *J, const char *name);
static int err_dom(JS *J, const char *name) { return jsx_err_dom(J, name); }
int jsx_err_dom(JS *J, const char *name) {
    jv ctor, exc; if (!js_get(J, J->global, js_intern_cstr(J, "DOMException"), &ctor) && js_typeof_is_callable(ctor)) {
        jstr *s = js_str_utf8(J, name, (uint32_t)strlen(name)); if (s) { jv a[1] = { jv_fromstr(s) }; js_push(J, a[0]); if (!js_construct(J, ctor, 1, a, &exc)) { J->sp--; J->exc = exc; return 1; } J->sp--; } }
    return js_throw(J, -1, "%s", name);
}
static int xml_name_ok(const char *s) {
    const unsigned char *p = (const unsigned char *)s; if (!*p) return 0;
    if (isalpha(*p)) { for (p++; *p; p++) if (strchr("\t\n\f\r />", *p)) return 0; return 1; }
    if (*p != ':' && *p != '_' && *p < 0x80) return 0;
    for (p++; *p; p++) if (!(isalnum(*p) || *p == '-' || *p == '.' || *p == ':' || *p == '_' || *p >= 0x80)) return 0;
    return 1;
}

static uint32_t doc_el(jsctx *X) { for (uint32_t c = dom_first_child(X->d, dom_document_node(X->d)); c; c = dom_next_sibling(X->d, c)) if (is_el(X, c)) return c; return 0; }
static uint32_t child_tag(jsctx *X, uint32_t p, uint32_t tag) { for (uint32_t c = dom_first_child(X->d, p); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == tag) return c; return 0; }
static uint32_t doc_el_of(jsctx *X, uint32_t doc) { for (uint32_t c = dom_first_child(X->d, doc); c; c = dom_next_sibling(X->d, c)) if (is_el(X, c)) return c; return 0; }
static uint32_t body_el(jsctx *X) { uint32_t h = doc_el(X); uint32_t b = h ? child_tag(X, h, T_body) : 0; return b ? b : (h ? child_tag(X, h, T_frameset) : 0); }
static uint32_t next_in_doc(jsctx *X, uint32_t n, uint32_t root) {
    uint32_t c = dom_first_child(X->d, n); if (c) return c;
    while (n && n != root) { uint32_t s = dom_next_sibling(X->d, n); if (s) return s; n = dom_parent(X->d, n); }
    return 0;
}
static int is_ancestor(jsctx *X, uint32_t anc, uint32_t n) { for (; n; n = dom_parent(X->d, n)) if (n == anc) return 1; return 0; }

enum { LK_CHILDREN = 1, LK_TAG, LK_NAME, LK_FORMS, LK_IMAGES, LK_LINKS, LK_ANCHORS, LK_ALL, LK_OPTIONS, LK_ELEMENTS, LK_ROWS, LK_CELLS, LK_TBODIES, LK_APPLETS, LK_EMBEDS, LK_ATTRS, LK_TRS, LK_CLASS };
typedef struct { int kind; uint32_t root; char name[64]; } jlist;
static jv make_list(jsctx *X, int kind, uint32_t root, const char *name) {
    jobj *o = js_obj_new(X->J, X->proto_list, C_HOST); if (!o) return JV_NULL; jlist *l = calloc(1, sizeof *l); if (!l) return JV_NULL; l->kind = kind; l->root = root; if (name) snprintf(l->name, sizeof l->name, "%s", name);
    o->host = &h_list; o->hdata = l; return jv_fromobj(o);
}
static int is_control(uint32_t t) { return t == T_input || t == T_select || t == T_textarea || t == T_button || t == T_fieldset || t == T_object; }
static int list_match(jsctx *X, jlist *l, uint32_t n) {
    if (!is_el(X, n)) return 0; uint32_t t = dom_node_atom(X->d, n);
    switch (l->kind) {
    case LK_CLASS: { const char *c = attr(X, n, "class"), *w = l->name; int any = 0; if (!c) return 0;
        while (*w) { while (isspace((unsigned char)*w)) w++; size_t wl = 0; while (w[wl] && !isspace((unsigned char)w[wl])) wl++; if (!wl) break;
            const char *p = c; int hit = 0; while (*p && !hit) { while (isspace((unsigned char)*p)) p++; size_t pl = 0; while (p[pl] && !isspace((unsigned char)p[pl])) pl++; if (pl == wl && !memcmp(p, w, wl)) hit = 1; p += pl; }
            if (!hit) return 0; any = 1; w += wl; }
        return any; }
    case LK_TAG: return !strcmp(l->name, "*") || !strcasecmp(l->name, dom_node_name(X->d, n));
    case LK_NAME: { const char *v = attr(X, n, "name"); return v && !strcmp(v, l->name); }
    case LK_FORMS: return t == T_form; case LK_IMAGES: return t == T_img; case LK_APPLETS: return t == T_applet; case LK_EMBEDS: return t == T_embed;
    case LK_LINKS: return (t == T_a || t == T_area) && attr(X, n, "href"); case LK_ANCHORS: return t == T_a && attr(X, n, "name");
    case LK_ALL: return 1; case LK_OPTIONS: return t == T_option;
    case LK_ELEMENTS: { if (!is_control(t) || t == T_object) return 0; if (t == T_input) { const char *ty = attr(X, n, "type"); if (ty && !strcasecmp(ty, "image")) return 0; } return 1; }
    case LK_TBODIES: return t == T_tbody;
    }
    return 0;
}
static void list_collect_raw(jsctx *X, jlist *l, vec *out) {
    vec_init(out, MEM_JS);
    if (l->kind == LK_CHILDREN) { for (uint32_t c = dom_first_child(X->d, l->root); c; c = dom_next_sibling(X->d, c)) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = c; } return; }
    if (l->kind == LK_ROWS) {
        static const uint32_t grp[3] = { T_thead, T_tbody, T_tfoot };
        for (int g = 0; g < 3; g++) for (uint32_t c = dom_first_child(X->d, l->root); c; c = dom_next_sibling(X->d, c)) {
            if (g == 1 && tag_of(X, c) == T_tr) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = c; }
            if (tag_of(X, c) == grp[g]) for (uint32_t r = dom_first_child(X->d, c); r; r = dom_next_sibling(X->d, r)) if (tag_of(X, r) == T_tr) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = r; }
        }
        return;
    }
    if (l->kind == LK_TRS) { for (uint32_t c = dom_first_child(X->d, l->root); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == T_tr) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = c; } return; }
    if (l->kind == LK_CELLS) { for (uint32_t c = dom_first_child(X->d, l->root); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == T_td || tag_of(X, c) == T_th) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = c; } return; }
    if (l->kind == LK_TBODIES) { for (uint32_t c = dom_first_child(X->d, l->root); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == T_tbody) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = c; } return; }
    for (uint32_t n = next_in_doc(X, l->root, l->root); n; n = next_in_doc(X, n, l->root)) if (list_match(X, l, n)) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = n; }
}

static const uint32_t *list_ref(jsctx *X, jlist *l, uint32_t *n) {
    struct lcache *c = 0;
    for (int i = 0; i < 4; i++) { struct lcache *e = &X->lc[i]; if (e->used && e->ver == X->d->lver && e->kind == l->kind && e->root == l->root && !strcmp(e->name, l->name)) { c = e; break; } }
    if (!c) {
        c = &X->lc[X->lc_next++ & 3]; if (c->used) vec_free(&c->v, sizeof(uint32_t));
        list_collect_raw(X, l, &c->v); c->used = 1; c->kind = l->kind; c->root = l->root; c->ver = X->d->lver; snprintf(c->name, sizeof c->name, "%s", l->name);
    }
    *n = c->v.len; return (const uint32_t *)c->v.data;
}
static void list_collect(jsctx *X, jlist *l, vec *out) {
    uint32_t n; const uint32_t *a = list_ref(X, l, &n); vec_init(out, MEM_JS);
    for (uint32_t i = 0; i < n; i++) { uint32_t *p = vec_push(out, sizeof(uint32_t)); if (p) *p = a[i]; }
}
static void dirty(jsctx *X) { page_mark_dirty(X->pg); }
void jsx_set_attr(jsctx *X, uint32_t n, const char *name, const char *val) {
    const char *old = dom_get_attribute(X->d, n, name); int same = old && !strcmp(old, val);
    dom_set_attribute(X->d, n, name, val);
    if (same) { jsx_ce_flush(X); return; }
    if (!strcasecmp(name, "style")) page_mark_style(X->pg, n); else page_mark_attr(X->pg, n, name);
    jsx_ce_flush(X);
}
void jsx_remove_attr(jsctx *X, uint32_t n, const char *name) {
    int had = dom_get_attribute(X->d, n, name) != 0; dom_remove_attribute(X->d, n, name); if (had) { page_mark_attr(X->pg, n, name); jsx_ce_flush(X); }
}
static void set_data(jsctx *X, uint32_t n, const char *t) {
    const char *was = dom_node_text(X->d, n); int swap = was && *was && *t, same = was && !strcmp(was, t);
    dom_set_text(X->d, n, t);
    if (same || dom_node_kind(X->d, n) == DOM_COMMENT) return;
    if (swap) page_mark_text(X->pg, n); else dirty(X);
}
static void text_of(jsctx *X, uint32_t n, strbuf *o) {
    for (uint32_t k = next_in_doc(X, n, n); k; k = next_in_doc(X, k, n)) if (dom_node_kind(X->d, k) == DOM_TEXT) strbuf_append_cstr(o, dom_node_text(X->d, k));
}
static int is_template(jsctx *X, uint32_t n) { return dom_node_kind(X->d, n) == DOM_ELEMENT && dom_node_atom(X->d, n) == T_template && !dom_element_ns(X->d, n); }
static uint32_t content_of(jsctx *X, uint32_t n) { return is_template(X, n) ? dom_template_content(X->d, n, 1) : n; }
static void inner_html(jsctx *X, uint32_t n, strbuf *o) { n = content_of(X, n); for (uint32_t c = dom_first_child(X->d, n); c; c = dom_next_sibling(X->d, c)) dom_serialize(X->d, c, o); }
static void clear_children(jsctx *X, uint32_t n) { uint32_t c; while ((c = dom_first_child(X->d, n))) dom_remove(X->d, c); }
static void set_inner_html(jsctx *X, uint32_t n, const char *html, uint32_t len) {
    uint32_t to = content_of(X, n); int plain = to == n && page_tree_plain(X->pg, n);
    clear_children(X, to); uint32_t fr = html_parse_fragment_ns(X->d, dom_node_atom(X->d, n), dom_element_ns(X->d, n), html, len); if (!fr) { dirty(X); return; }
    uint32_t c; while ((c = dom_first_child(X->d, fr))) { dom_remove(X->d, c); dom_append(X->d, to, c); }
    if (plain) page_mark_tree(X->pg, n, n, 0); else dirty(X);
}
static void set_text_content(jsctx *X, uint32_t n, const char *t) {
    if (dom_node_kind(X->d, n) == DOM_TEXT || dom_node_kind(X->d, n) == DOM_COMMENT) { set_data(X, n, t); return; }
    uint32_t only = dom_first_child(X->d, n); const char *was = only && !dom_next_sibling(X->d, only) && dom_node_kind(X->d, only) == DOM_TEXT ? dom_node_text(X->d, only) : 0;
    int swap = was && *was && *t;
    int plain = page_tree_plain(X->pg, n);
    clear_children(X, n); uint32_t nt = *t ? dom_create_text(X->d, t) : 0; if (nt) dom_append(X->d, n, nt);
    if (swap) page_mark_text(X->pg, nt); else if (plain) page_mark_tree(X->pg, n, n, 0); else dirty(X);
}
static uint32_t clone_node(jsctx *X, uint32_t n, int deep) {
    uint32_t c = 0; dom_node_type k = (dom_node_type)dom_node_kind(X->d, n);
    if (k == DOM_ELEMENT) { c = dom_create_element_ns(X->d, dom_node_name(X->d, n), dom_element_ns(X->d, n)); const char *an, *av; for (uint32_t i = 0; dom_attr_at(X->d, n, i, &an, &av); i++) dom_set_attribute(X->d, c, an, av);
        if (deep && is_template(X, n)) { uint32_t from = dom_template_content(X->d, n, 0), to = from ? dom_template_content(X->d, c, 1) : 0;
            for (uint32_t k2 = from ? dom_first_child(X->d, from) : 0; to && k2; k2 = dom_next_sibling(X->d, k2)) { uint32_t cc = clone_node(X, k2, 1); if (cc) dom_append(X->d, to, cc); } } }
    else if (k == DOM_TEXT) c = dom_create_text(X->d, dom_node_text(X->d, n)); else if (k == DOM_COMMENT) c = dom_create_comment(X->d, dom_node_text(X->d, n)); else if (k == DOM_DOCUMENT_FRAGMENT) c = dom_create_fragment(X->d);
    if (c && deep) for (uint32_t k2 = dom_first_child(X->d, n); k2; k2 = dom_next_sibling(X->d, k2)) { uint32_t cc = clone_node(X, k2, 1); if (cc) dom_append(X->d, c, cc); }
    return c;
}
static int insert_node(jsctx *X, uint32_t parent, uint32_t child, uint32_t before) {
    dom_node_type pk = (dom_node_type)dom_node_kind(X->d, parent), ck = (dom_node_type)dom_node_kind(X->d, child);
    if (pk != DOM_ELEMENT && pk != DOM_DOCUMENT && pk != DOM_DOCUMENT_FRAGMENT) return err_dom(X->J, "HIERARCHY_REQUEST_ERR");
    if (ck == DOM_DOCUMENT || is_ancestor(X, child, parent)) return err_dom(X->J, "HIERARCHY_REQUEST_ERR");
    if (before && dom_parent(X->d, before) != parent) return err_dom(X->J, "NOT_FOUND_ERR");
    if (child == before) return 0;
    uint32_t oldp = ck == DOM_DOCUMENT_FRAGMENT ? 0 : dom_parent(X->d, child);
    if (ck == DOM_DOCUMENT_FRAGMENT) { uint32_t c; while ((c = dom_first_child(X->d, child))) { dom_remove(X->d, c); if (before) dom_insert_before(X->d, parent, c, before); else dom_append(X->d, parent, c); } }
    else { if (dom_parent(X->d, child)) dom_remove(X->d, child); if (before) dom_insert_before(X->d, parent, child, before); else dom_append(X->d, parent, child); }
    if (ck == DOM_DOCUMENT_FRAGMENT || pk != DOM_ELEMENT) dirty(X); else page_mark_tree(X->pg, parent, child, oldp);
    if (X->newscripts.len) jsx_run_scripts(X); jsx_ce_flush(X); return 0;
}
static int index_among(jsctx *X, uint32_t n, uint32_t tagA, uint32_t tagB) {
    int i = 0; for (uint32_t c = dom_first_child(X->d, dom_parent(X->d, n)); c; c = dom_next_sibling(X->d, c)) { uint32_t t = tag_of(X, c); if (t == tagA || (tagB && t == tagB)) { if (c == n) return i; i++; } } return -1;
}

static uint32_t form_of(jsctx *X, uint32_t n) { for (uint32_t p = dom_parent(X->d, n); p; p = dom_parent(X->d, p)) if (tag_of(X, p) == T_form) return p; return 0; }
static void option_text(jsctx *X, uint32_t o, strbuf *b) { strbuf t; strbuf_init(&t, MEM_JS); text_of(X, o, &t); const char *s = strbuf_cstr(&t); int sp = 1; for (; *s; s++) { if (isspace((unsigned char)*s)) { if (!sp) strbuf_append(b, " ", 1); sp = 1; } else { strbuf_append(b, s, 1); sp = 0; } } if (b->len && strbuf_cstr(b)[b->len - 1] == ' ') strbuf_truncate(b, b->len - 1); strbuf_free(&t); }
typedef struct { uint32_t node; uint8_t has_value, checked, selected, is_text; char *value; } jorig;
static void remember(jsctx *X, uint32_t n) {
    jorig *o = (void *)X->origs.data; for (uint32_t i = 0; i < X->origs.len; i++) if (o[i].node == n) return;
    jorig *e = vec_push(&X->origs, sizeof(jorig)); if (!e) return; memset(e, 0, sizeof *e); e->node = n;
    const char *v = 0; strbuf t; strbuf_init(&t, MEM_JS);
    if (tag_of(X, n) == T_textarea) { text_of(X, n, &t); v = strbuf_cstr(&t); e->is_text = 1; } else v = attr(X, n, "value");
    if (v) { e->has_value = 1; e->value = strdup(v); }
    e->checked = attr(X, n, "checked") != 0; e->selected = attr(X, n, "selected") != 0; strbuf_free(&t);
}
static void select_options(jsctx *X, uint32_t sel, vec *out) { jlist l = { LK_OPTIONS, sel, "" }; list_collect(X, &l, out); }
static int select_index(jsctx *X, uint32_t sel) {
    vec v; select_options(X, sel, &v); uint32_t *a = (void *)v.data; int r = -1, first = -1; int multi = attr(X, sel, "multiple") != 0;
    for (uint32_t i = 0; i < v.len; i++) { if (first < 0) first = (int)i; if (attr(X, a[i], "selected")) { r = (int)i; if (!multi) {} break; } }
    if (r < 0 && !multi && first >= 0) { r = first; } vec_free(&v, sizeof(uint32_t)); return r;
}
static void select_set_index(jsctx *X, uint32_t sel, int idx) {
    vec v; select_options(X, sel, &v); uint32_t *a = (void *)v.data;
    for (uint32_t i = 0; i < v.len; i++) { remember(X, a[i]); if ((int)i == idx) dom_set_attribute(X->d, a[i], "selected", "selected"); else dom_remove_attribute(X->d, a[i], "selected"); }
    vec_free(&v, sizeof(uint32_t)); dirty(X);
}
static void option_value(jsctx *X, uint32_t o, strbuf *b) { const char *v = attr(X, o, "value"); if (v) strbuf_append_cstr(b, v); else option_text(X, o, b); }
typedef struct { uint32_t node; char *path; } jfile;
static const char *file_path(jsctx *X, uint32_t n) { jfile *f = (void *)X->files.data; for (uint32_t i = 0; i < X->files.len; i++) if (f[i].node == n) return f[i].path; return 0; }
static const char *base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
static jorig *value_default(jsctx *X, uint32_t n, const char *name) {
    if (tag_of(X, n) != T_input) return 0;
    const char *t = attr(X, n, "type"); int chk = !strcasecmp(name, "checked");
    if (chk) { if (!t || (strcasecmp(t, "checkbox") && strcasecmp(t, "radio"))) return 0; }
    else if (strcasecmp(name, "value")) return 0;
    else if (t && (!strcasecmp(t, "hidden") || !strcasecmp(t, "submit") || !strcasecmp(t, "button") || !strcasecmp(t, "reset") || !strcasecmp(t, "checkbox") || !strcasecmp(t, "radio") || !strcasecmp(t, "image"))) return 0;
    jorig *o = (void *)X->origs.data; for (uint32_t i = 0; i < X->origs.len; i++) if (o[i].node == n) return &o[i];
    return 0;
}
static const char *content_attr(jsctx *X, uint32_t n, const char *name) { jorig *o = value_default(X, n, name); if (!o) return dom_get_attribute(X->d, n, name); if (!strcasecmp(name, "checked")) return o->checked ? "checked" : 0; return o->has_value ? o->value : 0; }
static void control_value(jsctx *X, uint32_t n, strbuf *b) {
    uint32_t t = tag_of(X, n);
    if (t == T_textarea) { text_of(X, n, b); const char *dv = attr(X, n, "value"); if (!b->len && dv) strbuf_append_cstr(b, dv); return; }
    if (t == T_select) { int i = select_index(X, n); if (i < 0) return; vec v; select_options(X, n, &v); option_value(X, ((uint32_t *)v.data)[i], b); vec_free(&v, sizeof(uint32_t)); return; }
    if (t == T_option) { option_value(X, n, b); return; }
    { const char *ft = attr(X, n, "type"); if (t == T_input && ft && !strcasecmp(ft, "file")) { const char *fnm = jsx_file_name(X, n); if (fnm) { strbuf_append_cstr(b, "C:\\fakepath\\"); strbuf_append_cstr(b, fnm); } return; } }
    const char *v = attr(X, n, "value"); const char *ty = attr(X, n, "type");
    if (t == T_input && !v && ty && (!strcasecmp(ty, "checkbox") || !strcasecmp(ty, "radio"))) v = "on";
    if (v) strbuf_append_cstr(b, v);
}
void jsx_form_reset(jsctx *X, uint32_t form) {
    jorig *o = (void *)X->origs.data;
    for (uint32_t i = 0; i < X->origs.len; i++) {
        if (!is_ancestor(X, form, o[i].node)) continue; uint32_t n = o[i].node, t = tag_of(X, n);
        if (o[i].is_text) set_text_content(X, n, o[i].value ? o[i].value : "");
        else if (t == T_option) { if (o[i].selected) dom_set_attribute(X->d, n, "selected", "selected"); else dom_remove_attribute(X->d, n, "selected"); }
        else { if (o[i].has_value) dom_set_attribute(X->d, n, "value", o[i].value); else dom_remove_attribute(X->d, n, "value"); if (o[i].checked) dom_set_attribute(X->d, n, "checked", "checked"); else dom_remove_attribute(X->d, n, "checked"); }
    }
    dirty(X);
}
static void set_control_value(jsctx *X, uint32_t n, const char *val) {
    uint32_t t = tag_of(X, n);
    { const char *ft = attr(X, n, "type"); if (t == T_input && ft && !strcasecmp(ft, "file")) { if (!*val && file_path(X, n)) jsx_file_choose(X, n, 0); return; } }
    if (t != T_select) remember(X, n);
    if (t == T_textarea) set_text_content(X, n, val);
    else if (t == T_select) { vec v; select_options(X, n, &v); uint32_t *a = (void *)v.data; for (uint32_t i = 0; i < v.len; i++) { strbuf b; strbuf_init(&b, MEM_JS); option_value(X, a[i], &b); int m = !strcmp(strbuf_cstr(&b), val); strbuf_free(&b); if (m) { select_set_index(X, n, (int)i); break; } } vec_free(&v, sizeof(uint32_t)); }
    else { dom_set_attribute(X->d, n, "value", val); dirty(X); }
}
char *jsx_control_get(jsctx *X, uint32_t n) {
    strbuf b; strbuf_init(&b, MEM_JS);
    if (tag_of(X, n) == T_textarea) text_of(X, n, &b); else { const char *v = attr(X, n, "value"); strbuf_append_cstr(&b, v ? v : ""); }
    char *r = strdup(strbuf_cstr(&b)); strbuf_free(&b); return r;
}
void jsx_control_set(jsctx *X, uint32_t n, const char *v) { set_control_value(X, n, v); }
int jsx_select_step(jsctx *X, uint32_t n, int delta) {
    vec v; select_options(X, n, &v); uint32_t *a = (void *)v.data; int cur = 0, cnt = (int)v.len;
    for (int i = 0; i < cnt; i++) if (dom_get_attribute(X->d, a[i], "selected")) cur = i;
    vec_free(&v, sizeof(uint32_t)); int nx = cur + delta; if (nx < 0 || nx >= cnt) return 0;
    remember(X, n); select_set_index(X, n, nx); return 1;
}
int jsx_select_info(jsctx *X, uint32_t n, int *current) { vec v; select_options(X, n, &v); int c = (int)v.len; vec_free(&v, sizeof(uint32_t)); if (current) *current = select_index(X, n); return c; }
int jsx_select_label(jsctx *X, uint32_t n, int i, char *out, int cap) {
    vec v; select_options(X, n, &v); uint32_t o = i >= 0 && i < (int)v.len ? ((uint32_t *)v.data)[i] : 0; vec_free(&v, sizeof(uint32_t)); if (!o || cap < 1) return 0;
    const char *lab = attr(X, o, "label"); strbuf b; strbuf_init(&b, MEM_JS); if (lab) strbuf_append_cstr(&b, lab); else option_text(X, o, &b);
    size_t l = b.len < (size_t)cap - 1 ? b.len : (size_t)cap - 1; while (l && l < b.len && ((unsigned char)strbuf_cstr(&b)[l] & 0xc0) == 0x80) l--;
    memcpy(out, strbuf_cstr(&b), l); out[l] = 0; strbuf_free(&b); return attr(X, o, "disabled") ? -1 : 1;
}
void jsx_select_pick(jsctx *X, uint32_t n, int i) {
    int cur, cnt = jsx_select_info(X, n, &cur); if (i < 0 || i >= cnt || i == cur) return;
    remember(X, n); select_set_index(X, n, i); jsx_dispatch(X, n, "input", 0, 0, 0, 0, 0); jsx_dispatch(X, n, "change", 0, 0, 0, 0, 0);
}
const char *jsx_file_name(jsctx *X, uint32_t n) { const char *p = file_path(X, n); return p ? base_name(p) : 0; }
void jsx_file_choose(jsctx *X, uint32_t n, const char *path) {
    jfile *f = (void *)X->files.data, *slot = 0; for (uint32_t i = 0; i < X->files.len; i++) if (f[i].node == n) slot = &f[i];
    if (!slot) { slot = vec_push(&X->files, sizeof(jfile)); if (!slot) return; slot->node = n; slot->path = 0; }
    free(slot->path); slot->path = path && *path ? strdup(path) : 0; dirty(X); jsx_dispatch(X, n, "change", 0, 0, 0, 0, 0);
}
void jsx_files_free(jsctx *X) { jfile *f = (void *)X->files.data; for (uint32_t i = 0; i < X->files.len; i++) free(f[i].path); vec_free(&X->files, sizeof(jfile)); }
void jsx_list_click(jsctx *X, uint32_t n, int row, int mods) {
    vec v; select_options(X, n, &v); uint32_t *a = (void *)v.data; int cnt = (int)v.len; if (row < 0 || row >= cnt || attr(X, a[row], "disabled")) { vec_free(&v, sizeof(uint32_t)); return; }
    int multi = attr(X, n, "multiple") != 0, changed = 0, from = row, to = row;
    if (multi && (mods & 1)) for (int i = 0; i < cnt; i++) if (attr(X, a[i], "selected")) { from = i < row ? i : row; to = i < row ? row : i; break; }
    remember(X, n);
    for (int i = 0; i < cnt; i++) { int was = attr(X, a[i], "selected") != 0, want = i >= from && i <= to;
        if (multi && (mods & 2) && !(mods & 1)) want = i == row ? !was : was;
        if (want != was) { remember(X, a[i]); if (want) dom_set_attribute(X->d, a[i], "selected", "selected"); else dom_remove_attribute(X->d, a[i], "selected"); changed = 1; } }
    vec_free(&v, sizeof(uint32_t)); if (changed) { dirty(X); jsx_dispatch(X, n, "change", 0, 0, 0, 0, 0); }
}
static void set_checked(jsctx *X, uint32_t n, int on) {
    remember(X, n);
    const char *ty = attr(X, n, "type");
    if (on && ty && !strcasecmp(ty, "radio")) {
        const char *nm = attr(X, n, "name"); uint32_t f = form_of(X, n); uint32_t root = f; if (!root) { root = n; while (dom_parent(X->d, root)) root = dom_parent(X->d, root); }
        if (nm && *nm) for (uint32_t k = next_in_doc(X, root, root); k; k = next_in_doc(X, k, root)) if (k != n && tag_of(X, k) == T_input && form_of(X, k) == f) { const char *t2 = attr(X, k, "type"), *n2 = attr(X, k, "name"); if (t2 && !strcasecmp(t2, "radio") && n2 && !strcmp(n2, nm)) { remember(X, k); dom_remove_attribute(X->d, k, "checked"); } }
    }
    if (on) dom_set_attribute(X->d, n, "checked", "checked"); else dom_remove_attribute(X->d, n, "checked"); dirty(X);
}
static void urlenc(strbuf *o, const char *s) {
    for (; *s; s++) { unsigned char c = (unsigned char)*s; if (isalnum(c) || c == '*' || c == '-' || c == '.' || c == '_') strbuf_append(o, s, 1); else if (c == ' ') strbuf_append(o, "+", 1); else if (c == '\n') strbuf_append(o, "%0D%0A", 6); else { char t[4]; snprintf(t, sizeof t, "%%%02X", c); strbuf_append(o, t, 3); } }
}
static void quoted(strbuf *o, const char *s) { for (; *s; s++) { if (*s == '"') strbuf_append(o, "%22", 3); else if (*s == '\r' || *s == '\n') strbuf_append(o, " ", 1); else strbuf_append(o, s, 1); } }
static void form_pair(strbuf *out, const char *boundary, int *first, const char *nm, const char *val, int file) {
    if (!boundary) { if (!*first) strbuf_append(out, "&", 1); urlenc(out, nm); strbuf_append(out, "=", 1); urlenc(out, val); }
    else { strbuf_append_cstr(out, "--"); strbuf_append_cstr(out, boundary); strbuf_append_cstr(out, "\r\nContent-Disposition: form-data; name=\""); quoted(out, nm); strbuf_append_cstr(out, "\"");
        if (file) strbuf_append_cstr(out, "; filename=\"\"\r\nContent-Type: application/octet-stream"); strbuf_append_cstr(out, "\r\n\r\n"); if (!file) strbuf_append_cstr(out, val); strbuf_append_cstr(out, "\r\n"); }
    *first = 0;
}
int jsx_form_data(jsctx *X, uint32_t form, uint32_t submitter, const char *boundary, strbuf *out) {
    jlist l = { LK_ELEMENTS, form, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data; int first = 1;
    for (uint32_t i = 0; i < v.len; i++) {
        uint32_t n = a[i], t = tag_of(X, n); const char *nm = attr(X, n, "name"); if (!nm || !*nm || attr(X, n, "disabled") || t == T_fieldset) continue;
        const char *ty = attr(X, n, "type"); char tl[16] = ""; if (ty) snprintf(tl, sizeof tl, "%s", ty); for (char *p = tl; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (t == T_input) { if (!strcmp(tl, "submit") || !strcmp(tl, "image") || !strcmp(tl, "button") || !strcmp(tl, "reset")) { if (n != submitter || !strcmp(tl, "button") || !strcmp(tl, "reset")) continue; } if ((!strcmp(tl, "checkbox") || !strcmp(tl, "radio")) && !attr(X, n, "checked")) continue; }
        if (t == T_button) { if (n != submitter) continue; const char *bt = attr(X, n, "type"); if (bt && (!strcasecmp(bt, "button") || !strcasecmp(bt, "reset"))) continue; }
        if (t == T_select) { vec ov; select_options(X, n, &ov); uint32_t *oa = (void *)ov.data; int multi = attr(X, n, "multiple") != 0; int si = select_index(X, n);
            for (uint32_t k = 0; k < ov.len; k++) { int sel = multi ? attr(X, oa[k], "selected") != 0 : (int)k == si; if (!sel || attr(X, oa[k], "disabled")) continue; strbuf b; strbuf_init(&b, MEM_JS); option_value(X, oa[k], &b); form_pair(out, boundary, &first, nm, strbuf_cstr(&b), 0); strbuf_free(&b); }
            vec_free(&ov, sizeof(uint32_t)); continue; }
        if (t == T_input && !strcmp(tl, "file") && file_path(X, n)) {
            const char *path = file_path(X, n), *bn = base_name(path), *ext = strrchr(bn, '.'); FILE *fp = boundary ? fopen(path, "rb") : 0;
            if (!boundary) { form_pair(out, 0, &first, nm, bn, 0); continue; }
            const char *ct = !ext ? "application/octet-stream" : !strcasecmp(ext, ".txt") ? "text/plain" : !strcasecmp(ext, ".png") ? "image/png" : !strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg") ? "image/jpeg" : !strcasecmp(ext, ".gif") ? "image/gif" : !strcasecmp(ext, ".htm") || !strcasecmp(ext, ".html") ? "text/html" : "application/octet-stream";
            strbuf_append_cstr(out, "--"); strbuf_append_cstr(out, boundary); strbuf_append_cstr(out, "\r\nContent-Disposition: form-data; name=\""); quoted(out, nm); strbuf_append_cstr(out, "\"; filename=\""); quoted(out, bn);
            strbuf_append_cstr(out, "\"\r\nContent-Type: "); strbuf_append_cstr(out, ct); strbuf_append_cstr(out, "\r\n\r\n");
            if (fp) { char buf[4096]; size_t got, total = 0; while (total < (32u << 20) && (got = fread(buf, 1, sizeof buf, fp)) > 0) { strbuf_append(out, buf, (uint32_t)got); total += got; } fclose(fp); }
            strbuf_append_cstr(out, "\r\n"); first = 0; continue; }
        strbuf b; strbuf_init(&b, MEM_JS); control_value(X, n, &b);
        form_pair(out, boundary, &first, nm, strbuf_cstr(&b), t == T_input && !strcmp(tl, "file")); strbuf_free(&b);
    }
    if (boundary) { strbuf_append_cstr(out, "--"); strbuf_append_cstr(out, boundary); strbuf_append_cstr(out, "--\r\n"); }
    vec_free(&v, sizeof(uint32_t)); return 1;
}

static void css_name(const char *js, char *out, size_t cap) {
    size_t k = 0; if (!strcmp(js, "cssFloat") || !strcmp(js, "styleFloat")) { strcpy(out, "float"); return; }
    for (; *js && k + 2 < cap; js++) { if (isupper((unsigned char)*js)) { out[k++] = '-'; out[k++] = (char)tolower((unsigned char)*js); } else out[k++] = *js; } out[k] = 0;
}
typedef struct { char name[48]; char val[256]; } decl_s;
static int parse_style_attr(const char *s, decl_s *out, int max) {
    int n = 0; while (*s && n < max) {
        while (*s == ' ' || *s == ';' || *s == '\n' || *s == '\t') s++; const char *c = strchr(s, ':'); if (!c) break; const char *e = c; while (*e && *e != ';') e++; if (e < c) break;
        size_t nl = (size_t)(c - s); while (nl && isspace((unsigned char)s[nl - 1])) nl--; if (nl >= sizeof out[n].name) nl = sizeof out[n].name - 1; for (size_t i = 0; i < nl; i++) out[n].name[i] = (char)tolower((unsigned char)s[i]); out[n].name[nl] = 0;
        const char *v = c + 1; while (isspace((unsigned char)*v)) v++; size_t vl = (size_t)(e - v); while (vl && isspace((unsigned char)v[vl - 1])) vl--; if (vl >= sizeof out[n].val) vl = sizeof out[n].val - 1; memcpy(out[n].val, v, vl); out[n].val[vl] = 0; n++; s = *e ? e + 1 : e;
    }
    return n;
}
static void write_style_attr(jsctx *X, uint32_t node, decl_s *d, int n) {
    strbuf o; strbuf_init(&o, MEM_JS); for (int i = 0; i < n; i++) { if (!d[i].val[0]) continue; strbuf_append_cstr(&o, d[i].name); strbuf_append_cstr(&o, ": "); strbuf_append_cstr(&o, d[i].val); strbuf_append_cstr(&o, "; "); }
    if (o.len) strbuf_truncate(&o, o.len - 1);
    jsx_set_attr(X, node, "style", strbuf_cstr(&o)); strbuf_free(&o);
}
static jv make_style(jsctx *X, uint32_t node, int computed) {
    jobj *o = js_obj_new(X->J, X->proto_style, C_HOST); if (!o) return JV_NULL; o->host = &h_style; o->hdata = (void *)(uintptr_t)(node | (computed ? 0x80000000u : 0)); return jv_fromobj(o);
}
static void argb_css(uint32_t c, char *b, size_t cap) { if (c == 0) snprintf(b, cap, "transparent"); else if ((c >> 24) < 255) snprintf(b, cap, "rgba(%u, %u, %u, %.3g)", c >> 16 & 255, c >> 8 & 255, c & 255, (double)((int)((c >> 24) * 100 / 255.0 + .5)) / 100); else snprintf(b, cap, "rgb(%u, %u, %u)", c >> 16 & 255, c >> 8 & 255, c & 255); }
static void len_css(const clen *l, char *b, size_t cap) { if (l->t == LT_AUTO || l->t == LT_NONE) snprintf(b, cap, l->t == LT_NONE ? "none" : "auto"); else if (l->t == LT_PCT) snprintf(b, cap, "%g%%", l->v / (64.0 * cs_zoom)); else snprintf(b, cap, "%gpx", l->v / (64.0 * cs_zoom)); }
static int computed_value(jsctx *X, uint32_t node, const char *p, char *b, size_t cap) {
    page_sync(X->pg); const cstyle *c = page_cstyle(X->pg, node); if (!c) return 0; double r[4] = { 0, 0, 0, 0 }; int has = page_node_rect_css(X->pg, node, r);
    static const char *const disp[] = { "none","block","inline","list-item","run-in","inline-block","table","inline-table","table-row-group","table-header-group","table-footer-group","table-row","table-column-group","table-column","table-cell","table-caption","flex","inline-flex","grid","inline-grid","flow-root","contents" };
    static const char *const posn[] = { "static","relative","absolute","fixed" }, *const fl[] = { "none","left","right" }, *const clr[] = { "none","left","right","both" }, *const vis[] = { "visible","hidden","collapse" }, *const ov[] = { "visible","hidden","scroll","auto" };
    static const char *const ws[] = { "normal","nowrap","pre","pre-wrap","pre-line" }, *const ta[] = { "left","right","center","justify","center" }, *const fst[] = { "normal","italic","oblique" }, *const tt[] = { "none","capitalize","uppercase","lowercase" };
    static const char *const bst[] = { "none","hidden","dotted","dashed","solid","double","groove","ridge","inset","outset" }, *const cur[] = { "auto", "default", "pointer", "text", "wait", "crosshair", "move", "help", "none", "progress", "not-allowed", "grab", "grabbing", "col-resize", "row-resize", "n-resize", "e-resize", "s-resize", "w-resize", "ne-resize", "nw-resize", "se-resize", "sw-resize", "ew-resize", "ns-resize", "zoom-in", "zoom-out", "context-menu", "cell", "copy", "alias", "no-drop", "all-scroll", "vertical-text", "nesw-resize", "nwse-resize" };
    static const char *const ffn[] = { "sans-serif","serif","monospace","cursive","fantasy" };
    static const char *const side[] = { "top", "right", "bottom", "left" };
    if (!strcmp(p, "display")) snprintf(b, cap, "%s", disp[c->display <= D_CONTENTS ? c->display : D_BLOCK]); else if (!strcmp(p, "position")) snprintf(b, cap, "%s", c->sticky ? "sticky" : posn[c->position & 3]); else if (!strcmp(p, "float")) snprintf(b, cap, "%s", fl[c->floatp % 3]);
    else if (!strcmp(p, "clear")) snprintf(b, cap, "%s", clr[c->clear & 3]); else if (!strcmp(p, "visibility")) snprintf(b, cap, "%s", vis[c->visibility % 3]); else if (!strcmp(p, "overflow")) snprintf(b, cap, "%s", ov[c->overflow & 3]);
    else if (!strcmp(p, "white-space")) snprintf(b, cap, "%s", ws[c->white_space % 5]); else if (!strcmp(p, "text-align")) snprintf(b, cap, "%s", ta[c->text_align % 5]); else if (!strcmp(p, "font-style")) snprintf(b, cap, "%s", fst[c->font_style % 3]);
    else if (!strcmp(p, "text-transform")) snprintf(b, cap, "%s", tt[c->text_transform & 3]); else if (!strcmp(p, "cursor")) snprintf(b, cap, "%s", c->cursor < sizeof cur / sizeof *cur ? cur[c->cursor] : "auto"); else if (!strcmp(p, "font-family")) snprintf(b, cap, "%s", ffn[c->font_family % 5]);
    else if (!strcmp(p, "color")) argb_css(c->color, b, cap); else if (!strcmp(p, "background-color")) argb_css(c->bg_color, b, cap);
    else if (!strcmp(p, "font-size")) snprintf(b, cap, "%gpx", c->font_size / (64.0 * cs_zoom)); else if (!strcmp(p, "font-weight")) snprintf(b, cap, "%u", c->font_weight);
    else if (!strcmp(p, "text-decoration-style")) { static const char *const k[] = { "solid","double","dotted","dashed","wavy" }; snprintf(b, cap, "%s", k[c->deco_style < 5 ? c->deco_style : 0]); }
    else if (!strcmp(p, "text-decoration-color")) argb_css(c->deco_color ? c->deco_color : c->color, b, cap);
    else if (!strcmp(p, "outline-offset")) snprintf(b, cap, "%gpx", c->outline_offset / (64.0 * cs_zoom));
    else if (!strcmp(p, "text-decoration") || !strcmp(p, "text-decoration-line")) snprintf(b, cap, "%s", c->text_decoration ? (c->text_decoration & TD_UNDERLINE ? "underline" : c->text_decoration & TD_LINE_THROUGH ? "line-through" : c->text_decoration & TD_OVERLINE ? "overline" : "blink") : "none");
    else if (!strcmp(p, "z-index")) { if (c->z_auto) snprintf(b, cap, "auto"); else snprintf(b, cap, "%d", c->z_index); }
    else if (!strcmp(p, "line-height")) { if (c->line_height.t == LT_AUTO) snprintf(b, cap, "normal"); else if (c->line_height_num) snprintf(b, cap, "%gpx", (double)c->line_height.v / 4096.0 * c->font_size / (64.0 * cs_zoom)); else len_css(&c->line_height, b, cap); }
    else if (!strcmp(p, "width")) { if (has) snprintf(b, cap, "%gpx", r[2] - 0); else len_css(&c->width, b, cap); }
    else if (!strcmp(p, "height")) { if (has) snprintf(b, cap, "%gpx", r[3] - 0); else len_css(&c->height, b, cap); }
    else if (!strncmp(p, "margin-", 7)) { for (int i = 0; i < 4; i++) if (!strcmp(p + 7, side[i])) { len_css(&c->margin[i], b, cap); return 1; } return 0; }
    else if (!strncmp(p, "padding-", 8)) { for (int i = 0; i < 4; i++) if (!strcmp(p + 8, side[i])) { len_css(&c->padding[i], b, cap); return 1; } return 0; }
    else if (!strncmp(p, "border-", 7)) { for (int i = 0; i < 4; i++) { size_t l = strlen(side[i]); if (!strncmp(p + 7, side[i], l)) { const char *r2 = p + 7 + l; if (!strcmp(r2, "-width")) snprintf(b, cap, "%gpx", c->border_w[i] / (64.0 * cs_zoom)); else if (!strcmp(r2, "-style")) snprintf(b, cap, "%s", bst[c->border_style[i] % 10]); else if (!strcmp(r2, "-color")) argb_css(c->border_c[i], b, cap); else return 0; return 1; } } return 0; }
    else if (!strcmp(p, "top") || !strcmp(p, "right") || !strcmp(p, "bottom") || !strcmp(p, "left")) { for (int i = 0; i < 4; i++) if (!strcmp(p, side[i])) len_css(&c->off[i], b, cap); }
    else if (!strcmp(p, "letter-spacing")) snprintf(b, cap, "%gpx", c->letter_spacing / (64.0 * cs_zoom)); else if (!strcmp(p, "word-spacing")) snprintf(b, cap, "%gpx", c->word_spacing / (64.0 * cs_zoom));
    else if (!strcmp(p, "opacity")) {
        uint32_t up = dom_composed_parent(X->d, node); const cstyle *pc = up && dom_node_kind(X->d, up) == DOM_ELEMENT ? page_cstyle(X->pg, up) : 0;
        double o = c->transparent && !(pc && pc->transparent) ? 0 : (255 - c->fade) / 255.0; snprintf(b, cap, "%.2g", o); } else if (!strcmp(p, "list-style-type")) snprintf(b, cap, "%s", c->list_type == LS_DISC ? "disc" : c->list_type == LS_CIRCLE ? "circle" : c->list_type == LS_SQUARE ? "square" : c->list_type == LS_DECIMAL ? "decimal" : "none");
    else return 0;
    return 1;
}

static jv node_url(jsctx *X, const char *v) {
    strbuf o; strbuf_init(&o, MEM_JS); jv r; if (url_resolve(page_url(X->pg), v, &o)) r = jvs(X, strbuf_cstr(&o)); else r = jvs(X, v); strbuf_free(&o); return r;
}
static int is_viewport_el(jsctx *X, uint32_t n) { return n == (X->d->quirks == 2 ? body_el(X) : doc_el(X)); }
static double viewport_scroll_size(jsctx *X, int ax) {
    page_sync(X->pg); int vw, vh; page_viewport(X->pg, &vw, &vh); int d = ax ? page_doc_height_css(X->pg) : page_doc_width_css(X->pg), v = ax ? vh : vw; return d > v ? d : v;
}
static jv el_rect_prop(jsctx *X, uint32_t n, int which) {
    page_sync(X->pg); double r[4]; if (!page_node_rect_css(X->pg, n, r)) return jvn(0);
    switch (which) { case 0: return jvn(floor(r[2] + 0.5)); case 1: return jvn(floor(r[3] + 0.5)); case 2: return jvn(floor(r[0] + 0.5)); default: return jvn(floor(r[1] + 0.5)); }
}
static uint32_t offset_parent(jsctx *X, uint32_t n) {
    page_sync(X->pg); const cstyle *c = page_cstyle(X->pg, n); uint32_t body = body_el(X);
    if (!c || c->display == D_NONE || c->position == POS_FIXED || n == body || n == doc_el(X)) return 0;
    int self_static = c->position == POS_STATIC;
    for (uint32_t p = dom_parent(X->d, n); p && is_el(X, p); p = dom_parent(X->d, p)) {
        if (p == body) return p;
        const cstyle *pc = page_cstyle(X->pg, p); if (pc && pc->display == D_NONE) return 0;
        uint32_t t = tag_of(X, p); if ((pc && pc->position != POS_STATIC) || (self_static && (t == T_td || t == T_th || t == T_table))) return p;
    }
    return 0;
}
static jv el_offset(jsctx *X, uint32_t n, int ax) {
    uint32_t p = offset_parent(X, n); double r[4], q[4]; if (!page_node_rect_css(X->pg, n, r)) return jvn(0);
    double v = r[ax]; if (p && p != body_el(X) && page_node_rect_css(X->pg, p, q)) v -= q[ax];
    return jvn(floor(v + 0.5));
}
static jv doc_collection(jsctx *X, int kind, const char *nm) { return make_list(X, kind, dom_document_node(X->d), nm); }
static int doc_named(jsctx *X, jstr *key, jv *out) {
    char k[128]; keystr(key, k, sizeof k); if (!k[0]) return 0;
    if (!X->named_ok || X->named_ver != X->d->version) {
        X->named.len = 0; uint32_t root = dom_document_node(X->d);
        for (uint32_t n = next_in_doc(X, root, root); n; n = next_in_doc(X, n, root)) {
            uint32_t t = tag_of(X, n); if (t != T_form && t != T_img && t != T_applet && t != T_embed && t != T_object) continue;
            if (attr(X, n, "name")) { uint32_t *slot = vec_push(&X->named, sizeof n); if (slot) *slot = n; }
        }
        X->named_ok = 1; X->named_ver = X->d->version;
    }
    const uint32_t *a = (const void *)X->named.data;
    for (uint32_t i = 0; i < X->named.len; i++) { const char *nm = attr(X, a[i], "name"); if (nm && !strcmp(nm, k)) { *out = W(X, a[i]); return 1; } }
    return 0;
}
static int form_named(jsctx *X, uint32_t form, jstr *key, jv *out) {
    char k[128]; keystr(key, k, sizeof k); if (!k[0]) return 0; jlist l = { LK_ELEMENTS, form, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data; uint32_t found = 0; int cnt = 0;
    for (uint32_t i = 0; i < v.len; i++) { const char *nm = attr(X, a[i], "name"), *id = attr(X, a[i], "id"); if ((nm && !strcmp(nm, k)) || (id && !strcmp(id, k))) { if (!found) found = a[i]; cnt++; } }
    if (cnt > 1) { jlist ll = { LK_ELEMENTS, form, "" }; (void)ll; jobj *arr = js_array_new(X->J, 0); uint32_t ix = 0; for (uint32_t i = 0; i < v.len; i++) { const char *nm = attr(X, a[i], "name"), *id = attr(X, a[i], "id"); if ((nm && !strcmp(nm, k)) || (id && !strcmp(id, k))) js_put_index(X->J, arr, ix++, W(X, a[i])); } *out = jv_fromobj(arr); }
    else if (found) *out = W(X, found);
    vec_free(&v, sizeof(uint32_t)); return found != 0;
}
static const char *doc_color_attr(jstr *key) {
    static const char *const m[][2] = { { "bgColor", "bgcolor" }, { "fgColor", "text" }, { "linkColor", "link" }, { "vlinkColor", "vlink" }, { "alinkColor", "alink" } };
    if (key->len < 7 || key->len > 10 || key->s[key->len - 1] != 'r') return 0;
    char kb[16]; keystr(key, kb, sizeof kb); for (int i = 0; i < 5; i++) if (!strcmp(kb, m[i][0])) return m[i][1]; return 0;
}
static int scripted_value(jsctx *X, uint32_t n) {
    static const char *const types[] = { "range", "color", "email", "url", "number", "date", "month", "week", "time", "datetime-local" };
    const char *ty = dom_get_attribute(X->d, n, "type"); if (!ty) return 0;
    for (size_t i = 0; i < sizeof types / sizeof *types; i++) if (!strcasecmp(ty, types[i])) return 1;
    return 0;
}
#include "onevents.inc"
static int is_handler_name(const char *kb) {
    if (kb[0] != 'o' || kb[1] != 'n' || !kb[2] || strchr(kb, ' ')) return 0;
    char w[40]; if (snprintf(w, sizeof w, " %s ", kb + 2) >= (int)sizeof w) return 0;
    return strstr(on_names, w) != 0;
}
static int shadowed(jobj *o, jstr *key) {
    if (o->np && js_find_own(o, key)) return 1;
    for (jobj *p = o->proto; p && !(p->oflags & OF_BUILTIN); p = p->proto) if (p->np && js_find_own(p, key)) return 1;
    return 0;
}
static int node_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = CTX(J); uint32_t n = NODE(o); dom_document *d = X->d; dom_node_type k = (dom_node_type)dom_node_kind(d, n); uint32_t t = tag_of(X, n); int c = prop_code_at(X, key, k, n); char kb[64];
    if (X->builtins_marked && (c || (key->len > 2 && key->s[0] == 'o' && key->s[1] == 'n')) && shadowed(o, key)) return 0;
    if ((c == JP_localName || (k == DOM_DOCUMENT && n != dom_document_node(d))) && js_find_own(o, key)) return 0;
    if (k == DOM_DOCUMENT) { const char *ca = doc_color_attr(key); if (ca) { uint32_t b = body_el(X); const char *v = b ? dom_get_attribute(d, b, ca) : 0; *out = jvs(X, v ? v : ""); return 1; } }
    if (t == T_form && form_named(X, n, key, out)) return 1;
    if (c == JP_value && t == T_input && scripted_value(X, n)) return 0;
    if (!c) {
        if (key->len > 2 && key->s[0] == 'o' && key->s[1] == 'n' && is_handler_name(keystr(key, kb, sizeof kb))) { *out = jsx_node_event_get(X, n, kb + 2); return 1; }
        if (k == DOM_DOCUMENT) { if (doc_named(X, key, out)) return 1; }
        return 0;
    }
    if (c == JP_paused || c == JP_ended || c == JP_currentTime || c == JP_duration || c == JP_volume || c == JP_muted || c == JP_loop || c == JP_videoWidth || c == JP_videoHeight || c == JP_readyState) {
        page_media m; if (k == DOM_ELEMENT && page_media_info(X->pg, n, &m)) {
            *out = c == JP_paused ? jv_bool(m.paused) : c == JP_ended ? jv_bool(m.ended) : c == JP_muted ? jv_bool(m.muted) : c == JP_loop ? jv_bool(m.loop) : c == JP_currentTime ? jvn(m.t) : c == JP_duration ? (m.ready && m.duration > 0 ? jvn(m.duration) : jv_num(0.0 / 0.0))
                 : c == JP_volume ? jvn(m.volume) : c == JP_videoWidth ? jvn(m.w) : c == JP_videoHeight ? jvn(m.h) : jvn(m.state);
            return 1; }
        if (c != JP_readyState && c != JP_loop) return 0;
    }
    if (c >= 1000) {
        if (k != DOM_ELEMENT) return 0; int ri = c - 1000; const char *v = dom_get_attribute(d, n, reflect[ri].attr);
        if ((c - 1000) < NREFLECT && (!strcmp(reflect[ri].js, "width") || !strcmp(reflect[ri].js, "height")) && (t == T_img || t == T_object || t == T_embed || t == T_applet || t == T_iframe)) { int ax = !strcmp(reflect[ri].js, "width") ? 0 : 1; jv r = el_rect_prop(X, n, ax);
            double rc[4]; if (t == T_img && !page_node_rect_css(X->pg, n, rc)) { const char *av = attr(X, n, reflect[ri].attr), *sr = attr(X, n, "src"); int w = 0, h = 0; const cstyle *cs = page_cstyle(X->pg, n); const clen *l = cs ? (ax ? &cs->height : &cs->width) : 0; char cb[32] = "auto"; if (l) len_css(l, cb, sizeof cb);
                if (strstr(cb, "px")) r = jvn(atoi(cb)); else if (av) r = jvn(atoi(av)); else if (sr && page_image_size(X->pg, sr, &w, &h)) r = jvn(ax ? h : w); }
            *out = r; return 1; }
        if ((!strcmp(reflect[ri].js, "width") || !strcmp(reflect[ri].js, "height")) && is_canvas(X, n)) { *out = jvn(v && *v && atoi(v) >= 0 ? atoi(v) : reflect[ri].js[0] == 'w' ? 300 : 150); return 1; }
        if (t == T_input && !strcmp(reflect[ri].js, "size")) { *out = jvn(v ? atoi(v) : 20); return 1; }
        switch (reflect[ri].kind) {
        case 'B': *out = jv_bool(v != 0); break; case 'I': *out = jvn(v ? atoi(v) : 0); break;
        case 'U': if (v) *out = node_url(X, v); else *out = jvs(X, ""); break;
        default: if (!v && !strcmp(reflect[ri].js, "type")) { *out = jvs(X, t == T_input ? "text" : t == T_button ? "submit" : ""); break; } *out = jvs(X, v ? v : ""); break;
        }
        return 1;
    }
    switch (c) {
    case JP_nodeType: *out = jvn(k == DOM_DOCUMENT_TYPE ? 10 : (double)k == DOM_TEXT ? 3 : k == DOM_COMMENT ? 8 : k == DOM_DOCUMENT ? 9 : k == DOM_DOCUMENT_FRAGMENT ? 11 : 1); return 1;
    case JP_nodeName: case JP_tagName: {
        if (c == JP_tagName && k != DOM_ELEMENT) return 0; const char *nm = k == DOM_ELEMENT ? dom_node_name(d, n) : k == DOM_TEXT ? "#text" : k == DOM_COMMENT ? "#comment" : k == DOM_DOCUMENT ? "#document" : k == DOM_DOCUMENT_FRAGMENT ? "#document-fragment" : dom_node_name(d, n);
        char u[128]; size_t i = 0; int up = k == DOM_ELEMENT && !dom_element_ns(d, n); for (; nm && nm[i] && i < 127; i++) u[i] = up ? (char)toupper((unsigned char)nm[i]) : nm[i]; u[i] = 0; *out = jvs(X, u); return 1; }
    case JP_localName: *out = k == DOM_ELEMENT ? jvs(X, dom_node_name(d, n)) : JV_NULL; return 1;
    case JP_namespaceURI: { prop *own = js_find_own(o, js_intern_cstr(J, "__ns")); if (own) { *out = own->val; return 1; } uint32_t ns = k == DOM_ELEMENT ? dom_element_ns(d, n) : 0;
        *out = k != DOM_ELEMENT || ns == DOM_NS_XML ? JV_NULL : jvs(X, ns == DOM_NS_SVG ? "http://www.w3.org/2000/svg" : ns == DOM_NS_MATHML ? "http://www.w3.org/1998/Math/MathML" : "http://www.w3.org/1999/xhtml"); return 1; }
    case JP_classList: if (k != DOM_ELEMENT) return 0; *out = jsx_classlist(X, n); return 1;
    case JP_dataset: if (k != DOM_ELEMENT) return 0; *out = jsx_dataset(X, n); return 1;
    case JP_firstElementChild: case JP_lastElementChild: { uint32_t x = c == JP_firstElementChild ? dom_first_child(d, n) : dom_last_child(d, n); while (x && !is_el(X, x)) x = c == JP_firstElementChild ? dom_next_sibling(d, x) : dom_prev_sibling(d, x); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_nextElementSibling: case JP_previousElementSibling: { uint32_t x = n; do x = c == JP_nextElementSibling ? dom_next_sibling(d, x) : dom_prev_sibling(d, x); while (x && !is_el(X, x)); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_childElementCount: { uint32_t cnt = 0; for (uint32_t x = dom_first_child(d, n); x; x = dom_next_sibling(d, x)) if (is_el(X, x)) cnt++; *out = jvn(cnt); return 1; }
    case JP_content: if (k == DOM_ELEMENT && is_template(X, n)) { *out = W(X, dom_template_content(d, n, 1)); return 1; } return 0;
    case JP_nodeValue: case JP_data: if (k == DOM_ELEMENT && c == JP_data) { const char *v = t == T_object ? attr(X, n, "data") : 0; if (t != T_object) return 0; *out = v ? node_url(X, v) : jvs(X, ""); return 1; } if (k == DOM_TEXT || k == DOM_COMMENT) *out = jvs(X, dom_node_text(d, n)); else *out = JV_NULL; return 1;
    case JP_parentNode: { uint32_t p = dom_parent(d, n); *out = p ? W(X, p) : JV_NULL; return 1; }
    case JP_parentElement: { uint32_t p = dom_parent(d, n); *out = p && is_el(X, p) ? W(X, p) : JV_NULL; return 1; }
    case JP_childNodes: *out = make_list(X, LK_CHILDREN, n, 0); return 1;
    case JP_children: { jobj *arr = js_array_new(J, 0); uint32_t ix = 0; for (uint32_t ch = dom_first_child(d, n); ch; ch = dom_next_sibling(d, ch)) if (is_el(X, ch)) js_put_index(J, arr, ix++, W(X, ch)); *out = jv_fromobj(arr); return 1; }
    case JP_firstChild: { uint32_t x = dom_first_child(d, n); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_lastChild: { uint32_t x = dom_last_child(d, n); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_previousSibling: { uint32_t x = dom_prev_sibling(d, n); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_nextSibling: { uint32_t x = dom_next_sibling(d, n); *out = x ? W(X, x) : JV_NULL; return 1; }
    case JP_ownerDocument: {
        if (k == DOM_DOCUMENT) { *out = JV_NULL; return 1; }
        uint32_t root = n; while (dom_parent(d, root)) root = dom_parent(d, root);
        if (dom_node_kind(d, root) == DOM_DOCUMENT) { *out = W(X, root); return 1; }
        prop *od = js_find_own(o, js_intern_cstr(J, "__od")); *out = od && jv_isobj(od->val) ? od->val : W(X, dom_document_node(d)); return 1; }
    case JP_attributes: if (k != DOM_ELEMENT) { *out = JV_NULL; return 1; } return 0;
    case JP_id: *out = jvs(X, attr(X, n, "id") ? attr(X, n, "id") : ""); return 1;
    case JP_className: *out = jvs(X, attr(X, n, "class") ? attr(X, n, "class") : ""); return 1;
    case JP_htmlFor: *out = jvs(X, attr(X, n, "for") ? attr(X, n, "for") : ""); return 1;
    case JP_name: if (k != DOM_ELEMENT) return 0; *out = jvs(X, attr(X, n, "name") ? attr(X, n, "name") : ""); return 1;
    case JP_innerHTML: { if (k != DOM_ELEMENT && k != DOM_DOCUMENT && !(k == DOM_DOCUMENT_FRAGMENT && dom_shadow_host(d, n))) return 0; strbuf b; strbuf_init(&b, MEM_JS); inner_html(X, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; }
    case JP_outerHTML: { if (k != DOM_ELEMENT) return 0; strbuf b; strbuf_init(&b, MEM_JS); dom_serialize(d, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; }
    case JP_innerText: case JP_outerText: case JP_textContent: { strbuf b; strbuf_init(&b, MEM_JS); if (k == DOM_TEXT || k == DOM_COMMENT) strbuf_append_cstr(&b, dom_node_text(d, n)); else text_of(X, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; }
    case JP_text: { if (t == T_option || t == T_a || t == T_title || t == T_script || t == T_body) { strbuf b; strbuf_init(&b, MEM_JS); if (t == T_option) option_text(X, n, &b); else if (t == T_body) { const char *v = attr(X, n, "text"); strbuf_append_cstr(&b, v ? v : ""); } else text_of(X, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; } return 0; }
    case JP_style: if (k != DOM_ELEMENT) return 0; *out = make_style(X, n, 0); return 1;
    case JP_currentStyle: if (k != DOM_ELEMENT) return 0; *out = make_style(X, n, 1); return 1;
    case JP_offsetWidth: *out = el_rect_prop(X, n, 0); return 1;
    case JP_clientWidth: if (is_viewport_el(X, n)) { int vw, vh; page_viewport(X->pg, &vw, &vh); *out = jvn(vw); } else *out = el_rect_prop(X, n, 0); return 1;
    case JP_scrollWidth: { if (is_viewport_el(X, n)) { *out = jvn(viewport_scroll_size(X, 0)); return 1; } int v; if (page_el_scroll(X->pg, n, 0, 0, &v, 0)) *out = jvn(v); else *out = el_rect_prop(X, n, 0); return 1; }
    case JP_offsetHeight: *out = el_rect_prop(X, n, 1); return 1;
    case JP_clientHeight: if (is_viewport_el(X, n)) { int vw, vh; page_viewport(X->pg, &vw, &vh); *out = jvn(vh); } else *out = el_rect_prop(X, n, 1); return 1;
    case JP_scrollHeight: { if (is_viewport_el(X, n)) { *out = jvn(viewport_scroll_size(X, 1)); return 1; } int v; if (page_el_scroll(X->pg, n, 0, 0, 0, &v)) *out = jvn(v); else *out = el_rect_prop(X, n, 1); return 1; }
    case JP_offsetLeft: *out = el_offset(X, n, 0); return 1; case JP_offsetTop: *out = el_offset(X, n, 1); return 1;
    case JP_clientLeft: case JP_clientTop: *out = jvn(0); return 1;
    case JP_scrollTop: case JP_scrollLeft: { if (is_viewport_el(X, n)) { *out = jvn((c == JP_scrollTop ? X->scroll_y : X->scroll_x) / cs_zoom); return 1; } int x = 0, y = 0; page_el_scroll(X->pg, n, &x, &y, 0, 0); *out = jvn(c == JP_scrollTop ? y : x); return 1; }
    case JP_offsetParent: { uint32_t op = k == DOM_ELEMENT ? offset_parent(X, n) : 0; *out = op ? W(X, op) : JV_NULL; return 1; }
    case JP_value: { if (k != DOM_ELEMENT) return 0; strbuf b; strbuf_init(&b, MEM_JS); control_value(X, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; }
    case JP_defaultValue: { const char *v = content_attr(X, n, "value"); *out = jvs(X, v ? v : ""); return 1; }
    case JP_checked: *out = jv_bool(attr(X, n, "checked") != 0); return 1; case JP_defaultChecked: *out = jv_bool(content_attr(X, n, "checked") != 0); return 1;
    case JP_selected: case JP_defaultSelected: *out = jv_bool(attr(X, n, "selected") != 0); return 1;
    case JP_selectedIndex: if (t != T_select) return 0; *out = jvn(select_index(X, n)); return 1;
    case JP_options: if (t != T_select) return 0; *out = make_list(X, LK_OPTIONS, n, 0); return 1;
    case JP_length: if (t == T_select) { vec v; select_options(X, n, &v); *out = jvn(v.len); vec_free(&v, sizeof(uint32_t)); return 1; } if (t == T_form) { jlist l = { LK_ELEMENTS, n, "" }; vec v; list_collect(X, &l, &v); *out = jvn(v.len); vec_free(&v, sizeof(uint32_t)); return 1; } if (k == DOM_TEXT || k == DOM_COMMENT) { *out = jvn(strlen(dom_node_text(d, n))); return 1; } return 0;
    case JP_form: { uint32_t f = form_of(X, n); *out = f ? W(X, f) : JV_NULL; return 1; }
    case JP_elements: if (t != T_form) return 0; *out = make_list(X, LK_ELEMENTS, n, 0); return 1;
    case JP_type: { const char *v = attr(X, n, "type"); if (t == T_select) { *out = jvs(X, attr(X, n, "multiple") ? "select-multiple" : "select-one"); return 1; } if (t == T_textarea) { *out = jvs(X, "textarea"); return 1; } if (t == T_input) { char tl[32]; snprintf(tl, sizeof tl, "%s", v ? v : "text"); for (char *p = tl; *p; p++) *p = (char)tolower((unsigned char)*p); *out = jvs(X, tl); return 1; } if (t == T_button) { *out = jvs(X, v ? v : "submit"); return 1; } *out = jvs(X, v ? v : ""); return 1; }
    case JP_label: if (t == T_option || t == T_optgroup) { strbuf b; strbuf_init(&b, MEM_JS); const char *v = attr(X, n, "label"); if (v) strbuf_append_cstr(&b, v); else option_text(X, n, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; } return 0;
    case JP_index: if (t == T_option) { int i = 0; uint32_t sel = dom_parent(d, n); while (sel && tag_of(X, sel) != T_select) sel = dom_parent(d, sel); if (sel) { vec v; select_options(X, sel, &v); uint32_t *a = (void *)v.data; for (uint32_t q = 0; q < v.len; q++) if (a[q] == n) i = (int)q; vec_free(&v, sizeof(uint32_t)); } *out = jvn(i); return 1; } return 0;
    case JP_complete: if (t == T_img) { const char *sr = attr(X, n, "src"); int w = 0, h = 0; if (sr && *sr) page_image_size(X->pg, sr, &w, &h); *out = JV_TRUE; return 1; } return 0;
    case JP_naturalWidth: case JP_naturalHeight: if (t == T_img) { int w = 0, h = 0; const char *sr = attr(X, n, "src"); if (sr) page_image_size(X->pg, sr, &w, &h); *out = jvn(c == JP_naturalWidth ? w : h); return 1; } return 0;
    case JP_rows: if (t == T_table) { *out = make_list(X, LK_ROWS, n, 0); return 1; } if (t == T_thead || t == T_tbody || t == T_tfoot) { *out = make_list(X, LK_TRS, n, 0); return 1; } if (t == T_textarea) { const char *v = attr(X, n, "rows"); *out = jvn(v ? atoi(v) : 2); return 1; } return 0;
    case JP_cells: if (t == T_tr) { *out = make_list(X, LK_CELLS, n, 0); return 1; } return 0;
    case JP_tBodies: if (t == T_table) { *out = make_list(X, LK_TBODIES, n, 0); return 1; } return 0;
    case JP_tHead: if (t == T_table) { uint32_t x = child_tag(X, n, T_thead); *out = x ? W(X, x) : JV_NULL; return 1; } return 0;
    case JP_tFoot: if (t == T_table) { uint32_t x = child_tag(X, n, T_tfoot); *out = x ? W(X, x) : JV_NULL; return 1; } return 0;
    case JP_caption: if (t == T_table) { uint32_t x = child_tag(X, n, T_caption); *out = x ? W(X, x) : JV_NULL; return 1; } return 0;
    case JP_rowIndex: if (t == T_tr) { uint32_t tb = dom_parent(d, n); while (tb && tag_of(X, tb) != T_table) tb = dom_parent(d, tb); int idx = -1; if (tb) { jlist l = { LK_ROWS, tb, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data; for (uint32_t i = 0; i < v.len; i++) if (a[i] == n) idx = (int)i; vec_free(&v, sizeof(uint32_t)); } *out = jvn(idx); return 1; } return 0;
    case JP_sectionRowIndex: if (t == T_tr) { *out = jvn(index_among(X, n, T_tr, 0)); return 1; } return 0;
    case JP_cellIndex: if (t == T_td || t == T_th) { *out = jvn(index_among(X, n, T_td, T_th)); return 1; } return 0;
    case JP_specified: return 0;
    case JP_frames: case JP_contentDocument: case JP_contentWindow: return 0;
    case JP_dir: case JP_lang: break;
    }
    if (k == DOM_DOCUMENT) {
        switch (c) {
        case JP_documentElement: { uint32_t e = doc_el_of(X, n); *out = e ? W(X, e) : JV_NULL; return 1; }
        case JP_body: { uint32_t h = doc_el_of(X, n), e = n == dom_document_node(d) ? body_el(X) : h ? child_tag(X, h, T_body) : 0; *out = e ? W(X, e) : JV_NULL; return 1; }
        case JP_head: { uint32_t h = doc_el(X); uint32_t e = h ? child_tag(X, h, T_head) : 0; *out = e ? W(X, e) : JV_NULL; return 1; }
        case JP_title: { uint32_t h = doc_el(X); uint32_t hd = h ? child_tag(X, h, T_head) : 0; uint32_t tt = 0; if (hd) tt = child_tag(X, hd, T_title); if (!tt) for (uint32_t q = next_in_doc(X, n, n); q; q = next_in_doc(X, q, n)) if (tag_of(X, q) == T_title) { tt = q; break; } strbuf b; strbuf_init(&b, MEM_JS); if (tt) text_of(X, tt, &b); *out = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 1; }
        case JP_cookie: *out = jvs(X, page_cookie_get(X->pg)); return 1;
        case JP_referrer: *out = jvs(X, ""); return 1; case JP_URL: *out = jvs(X, page_url(X->pg)); return 1;
        case JP_domain: { url u; url_init(&u); const char *h = ""; if (url_parse(&u, 0, page_url(X->pg))) h = strbuf_cstr(&u.host); *out = jvs(X, h); url_free(&u); return 1; }
        case JP_forms: *out = doc_collection(X, LK_FORMS, 0); return 1; case JP_images: *out = doc_collection(X, LK_IMAGES, 0); return 1;
        case JP_links: *out = doc_collection(X, LK_LINKS, 0); return 1; case JP_anchors: *out = doc_collection(X, LK_ANCHORS, 0); return 1;
        case JP_applets: *out = doc_collection(X, LK_APPLETS, 0); return 1; case JP_embeds: case JP_plugins: *out = doc_collection(X, LK_EMBEDS, 0); return 1;
        case JP_all: *out = doc_collection(X, LK_ALL, 0); return 1;
        case JP_location: *out = jv_fromobj(X->location); return 1;
        case JP_readyState: *out = jvs(X, X->ready == 0 ? "loading" : X->ready == 1 ? "interactive" : "complete"); return 1;
        case JP_defaultView: *out = jv_fromobj(X->window); return 1;
        case JP_compatMode: *out = jvs(X, d->quirks == 2 ? "BackCompat" : "CSS1Compat"); return 1;
        case JP_doctype: { for (uint32_t q = dom_first_child(d, n); q; q = dom_next_sibling(d, q)) if (dom_node_kind(d, q) == DOM_DOCUMENT_TYPE) { *out = W(X, q); return 1; } *out = JV_NULL; return 1; }
        case JP_implementation: return 0;
        case JP_lastModified: *out = jvs(X, "01/01/1970 00:00:00"); return 1;
        case JP_characterSet: case JP_charset: *out = jvs(X, page_charset(X->pg)); return 1;
        case JP_activeElement: { uint32_t f = X->focus ? X->focus : body_el(X); *out = f ? W(X, f) : JV_NULL; return 1; }
        case JP_designMode: *out = jvs(X, "off"); return 1;
        }
    }
    if (c == JP_title || c == JP_dir || c == JP_lang || c == JP_charset) { const char *v = attr(X, n, jp_names[c]); *out = jvs(X, v ? v : ""); return 1; }
    return 0;
}

static int str_arg(jsctx *X, jv v, char **s, uint32_t *n) { *s = jsx_tostr(X, v, n); return *s != 0; }
static int node_put(JS *J, jobj *o, jstr *key, jv v);
static int node_put_(JS *J, jobj *o, jstr *key, jv v) {
    if (NODE(o) != dom_document_node(CTX(J)->d) && dom_node_kind(CTX(J)->d, NODE(o)) == DOM_DOCUMENT && js_find_own(o, key)) return 0;
    jsctx *X = CTX(J); uint32_t n = NODE(o); dom_document *d = X->d; dom_node_type k = (dom_node_type)dom_node_kind(d, n); uint32_t t = tag_of(X, n); int c = prop_code_at(X, key, k, n); char kb[64]; char *s; uint32_t sl;
    if (X->builtins_marked && (c || (key->len > 2 && key->s[0] == 'o' && key->s[1] == 'n')) && shadowed(o, key)) return 0;
    if (k == DOM_DOCUMENT) { const char *ca = doc_color_attr(key); if (ca) { uint32_t b = body_el(X); if (!str_arg(X, v, &s, &sl)) return -1; if (b) { dom_set_attribute(d, b, ca, s); dirty(X); } free(s); return 1; } }
    if (!c) {
        if (key->len > 2 && key->s[0] == 'o' && key->s[1] == 'n' && is_handler_name(keystr(key, kb, sizeof kb))) { jsx_node_event_put(X, n, kb + 2, v); return 1; }
        return 0;
    }
    if (c == JP_value && t == T_input && scripted_value(X, n)) return 0;
    if (c >= 1000) {
        if (k != DOM_ELEMENT) return 0; int ri = c - 1000;
        if (reflect[ri].kind == 'B') { if (js_to_boolean(v)) jsx_set_attr(X, n, reflect[ri].attr, reflect[ri].attr); else jsx_remove_attr(X, n, reflect[ri].attr); }
        else { if (!str_arg(X, v, &s, &sl)) return -1; jsx_set_attr(X, n, reflect[ri].attr, s); free(s); if (is_canvas(X, n) && (!strcmp(reflect[ri].attr, "width") || !strcmp(reflect[ri].attr, "height"))) page_canvas_reset(X->pg, n); if (tag_of(X, n) == T_img && !strcmp(reflect[ri].attr, "src")) jsx_queue_img(X, n); if (X->newscripts.len && !strcmp(reflect[ri].attr, "src")) jsx_run_scripts(X); }
        return 1;
    }
    switch (c) {
    case JP_id: case JP_className: case JP_classList: case JP_htmlFor: case JP_name: case JP_title: case JP_dir: case JP_lang: case JP_charset: case JP_type: case JP_label: {
        if (k != DOM_ELEMENT) break; const char *an = c == JP_className || c == JP_classList ? "class" : c == JP_htmlFor ? "for" : jp_names[c]; if (!str_arg(X, v, &s, &sl)) return -1; jsx_set_attr(X, n, an, s); free(s); return 1; }
    case JP_innerHTML: if (k != DOM_ELEMENT && !(k == DOM_DOCUMENT_FRAGMENT && dom_shadow_host(X->d, n))) return 0; if (!str_arg(X, v, &s, &sl)) return -1; set_inner_html(X, n, s, sl); free(s); return 1;
    case JP_outerHTML: { if (k != DOM_ELEMENT) return 0; uint32_t p = dom_parent(d, n); if (!p) return 1; if (!str_arg(X, v, &s, &sl)) return -1; uint32_t fr = html_parse_fragment_utf8(d, tag_of(X, p), s, sl); free(s); if (fr) { uint32_t ch; while ((ch = dom_first_child(d, fr))) { dom_remove(d, ch); dom_insert_before(d, p, ch, n); } } dom_remove(d, n); dirty(X); return 1; }
    case JP_innerText: case JP_textContent: case JP_text: case JP_outerText: if (c == JP_text && t != T_option && t != T_a && t != T_title && t != T_script) return 0; if (k == DOM_ELEMENT || k == DOM_TEXT || k == DOM_COMMENT) { if (!str_arg(X, v, &s, &sl)) return -1; set_text_content(X, n, s); free(s); return 1; } return 0;
    case JP_nodeValue: case JP_data: if (k == DOM_TEXT || k == DOM_COMMENT) { if (!str_arg(X, v, &s, &sl)) return -1; set_data(X, n, s); free(s); return 1; } if (c == JP_data && k == DOM_ELEMENT && t == T_object) { if (!str_arg(X, v, &s, &sl)) return -1; dom_set_attribute(d, n, "data", s); free(s); dirty(X); return 1; } return c == JP_data ? 0 : 1;
    case JP_currentTime: case JP_volume: case JP_muted: case JP_loop: { page_media m; if (k != DOM_ELEMENT || !page_media_info(X->pg, n, &m)) return 0; double dv = 0;
        if (c == JP_muted || c == JP_loop) dv = js_to_boolean(v); else if (js_to_number(J, v, &dv)) return -1;
        page_media_control(X->pg, n, c == JP_currentTime ? PAGE_MEDIA_SEEK : c == JP_volume ? PAGE_MEDIA_VOLUME : c == JP_muted ? PAGE_MEDIA_MUTED : PAGE_MEDIA_LOOP, dv); return 1; }
    case JP_value: { if (k != DOM_ELEMENT) return 0; if (!str_arg(X, v, &s, &sl)) return -1; set_control_value(X, n, s); free(s); return 1; }
    case JP_checked: set_checked(X, n, js_to_boolean(v)); return 1; case JP_defaultChecked: set_checked(X, n, js_to_boolean(v)); return 1;
    case JP_selected: case JP_defaultSelected: { if (js_to_boolean(v)) { uint32_t sel = dom_parent(d, n); while (sel && tag_of(X, sel) != T_select) sel = dom_parent(d, sel); if (sel && !attr(X, sel, "multiple")) { vec ov; select_options(X, sel, &ov); uint32_t *a = (void *)ov.data; for (uint32_t i = 0; i < ov.len; i++) if (a[i] != n) dom_remove_attribute(d, a[i], "selected"); vec_free(&ov, sizeof(uint32_t)); } dom_set_attribute(d, n, "selected", "selected"); } else dom_remove_attribute(d, n, "selected"); dirty(X); return 1; }
    case JP_selectedIndex: { if (t != T_select) return 0; double dv; if (js_to_number(J, v, &dv)) return -1; select_set_index(X, n, (int)dv); return 1; }
    case JP_length: if (t == T_select) { double dv; if (js_to_number(J, v, &dv)) return -1; vec ov; select_options(X, n, &ov); uint32_t *a = (void *)ov.data; for (uint32_t i = (uint32_t)(dv < 0 ? 0 : dv); i < ov.len; i++) dom_remove(d, a[i]); vec_free(&ov, sizeof(uint32_t)); dirty(X); return 1; } return 0;
    case JP_style: { if (k != DOM_ELEMENT) return 0; if (!str_arg(X, v, &s, &sl)) return -1; jsx_set_attr(X, n, "style", s); free(s); return 1; }
    case JP_scrollTop: case JP_scrollLeft: { double dv; if (js_to_number(J, v, &dv)) return -1; if (!(dv >= -1e7 && dv <= 1e7)) return 1;
        if (is_viewport_el(X, n)) { page_set_scroll(X->pg, c == JP_scrollLeft ? (int)(dv * cs_zoom) : X->scroll_x, c == JP_scrollTop ? (int)(dv * cs_zoom) : X->scroll_y); return 1; }
        int x = 0, y = 0; if (page_el_scroll(X->pg, n, &x, &y, 0, 0)) page_el_scroll_to(X->pg, n, c == JP_scrollLeft ? (int)dv : x, c == JP_scrollTop ? (int)dv : y); return 1; }
    case JP_title + 1000: break;
    default: break;
    }
    if (k == DOM_DOCUMENT) {
        switch (c) {
        case JP_title: { uint32_t h = doc_el(X), hd = h ? child_tag(X, h, T_head) : 0, tt = hd ? child_tag(X, hd, T_title) : 0; if (!str_arg(X, v, &s, &sl)) return -1; if (!tt && hd) { tt = dom_create_element(d, "title"); dom_append(d, hd, tt); } if (tt) set_text_content(X, tt, s); free(s); return 1; }
        case JP_cookie: if (!str_arg(X, v, &s, &sl)) return -1; page_cookie_set(X->pg, s); free(s); return 1;
        case JP_location: { if (!str_arg(X, v, &s, &sl)) return -1; snprintf(X->nav_url, sizeof X->nav_url, "%s", s); X->pending_nav = 1; X->nav_replace = 0; free(s); return 1; }
        case JP_body: return 1;
        }
    }
    return 0;
}

static uint32_t self_node(jsctx *X, jv self) { return jsx_node_of(X, self); }
#define SELFN uint32_t n = self_node(X, self); if (!n) return js_throw(J, 2, "Illegal invocation")
#define M(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define BEGIN jsctx *X = CTX(J); (void)X; (void)self; (void)argc; (void)argv; (void)ret
int jsx_insert_node(jsctx *X, uint32_t parent, uint32_t child, uint32_t before) { return insert_node(X, parent, child, before); }
M(m_appendChild) { BEGIN; SELFN; uint32_t c = jsx_node_of(X, ARG(0)); if (!c) return js_throw(J, 2, "Argument is not a Node"); if (insert_node(X, n, c, 0)) return 1; *ret = ARG(0); return 0; }
M(m_insertBefore) { BEGIN; SELFN; uint32_t c = jsx_node_of(X, ARG(0)); if (!c) return js_throw(J, 2, "Argument is not a Node"); uint32_t b = JV_TAGOF(ARG(1)) == JT_NULL || JV_TAGOF(ARG(1)) == JT_UNDEF ? 0 : jsx_node_of(X, ARG(1)); if (insert_node(X, n, c, b)) return 1; *ret = ARG(0); return 0; }
M(m_removeChild) { BEGIN; SELFN; uint32_t c = jsx_node_of(X, ARG(0)); if (!c || dom_parent(X->d, c) != n) return err_dom(J, "NOT_FOUND_ERR"); dom_remove(X->d, c); if (dom_node_kind(X->d, n) == DOM_ELEMENT) page_mark_tree(X->pg, n, 0, 0); else dirty(X); *ret = ARG(0); jsx_ce_flush(X); return 0; }
M(m_replaceChild) { BEGIN; SELFN; uint32_t nc = jsx_node_of(X, ARG(0)), oc = jsx_node_of(X, ARG(1)); if (!nc || !oc || dom_parent(X->d, oc) != n) return err_dom(J, "NOT_FOUND_ERR"); if (nc == oc) { *ret = ARG(1); return 0; } if (insert_node(X, n, nc, oc)) return 1; dom_remove(X->d, oc); dirty(X); *ret = ARG(1); jsx_ce_flush(X); return 0; }
M(m_cloneNode) { BEGIN; SELFN; uint32_t c = clone_node(X, n, js_to_boolean(ARG(0))); *ret = c ? W(X, c) : JV_NULL; return 0; }
M(m_hasChildNodes) { BEGIN; SELFN; *ret = jv_bool(dom_first_child(X->d, n) != 0); return 0; }
M(m_hasAttributes) { BEGIN; SELFN; const char *a, *b; *ret = jv_bool(dom_attr_at(X->d, n, 0, &a, &b)); return 0; }
M(m_contains) { BEGIN; SELFN; uint32_t o = jsx_node_of(X, ARG(0)); *ret = jv_bool(o && is_ancestor(X, n, o)); return 0; }
M(m_normalize) { BEGIN; SELFN; dom_normalize(X->d, n); dirty(X); return 0; }
M(m_getAttribute) { BEGIN; SELFN; char *s; uint32_t l; if (!str_arg(X, ARG(0), &s, &l)) return 1; const char *v = is_el(X, n) ? content_attr(X, n, s) : 0; free(s); *ret = v ? jvs(X, v) : JV_NULL; return 0; }
M(m_setAttribute) { BEGIN; SELFN; char *a, *b; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; if (!str_arg(X, ARG(1), &b, &l)) { free(a); return 1; } if (is_el(X, n)) { jorig *o = value_default(X, n, a); if (o && !strcasecmp(a, "checked")) o->checked = 1; else if (o) { free(o->value); o->value = strdup(b); o->has_value = 1; } else jsx_set_attr(X, n, a, b); jsx_drop_attr_handler(X, n, a); if (o) dirty(X); if (tag_of(X, n) == T_img && !strcasecmp(a, "src")) jsx_queue_img(X, n); if (X->newscripts.len && !strcasecmp(a, "src")) jsx_run_scripts(X); } free(a); free(b); return 0; }
M(m_removeAttribute) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; if (is_el(X, n)) { jorig *o = value_default(X, n, a); if (o && !strcasecmp(a, "checked")) o->checked = 0; else if (o) { free(o->value); o->value = 0; o->has_value = 0; } else jsx_remove_attr(X, n, a); jsx_drop_attr_handler(X, n, a); if (o) dirty(X); } free(a); return 0; }
M(m_hasAttribute) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; *ret = jv_bool(is_el(X, n) && content_attr(X, n, a) != 0); free(a); return 0; }
M(m_play) { BEGIN; SELFN; page_media_control(X->pg, n, PAGE_MEDIA_PLAY, 0); return 0; }
M(m_pause) { BEGIN; SELFN; page_media_control(X->pg, n, PAGE_MEDIA_PAUSE, 0); return 0; }
M(m_load) { BEGIN; SELFN; page_media m; page_media_info(X->pg, n, &m); return 0; }
M(m_canPlayType) { BEGIN; char t[128] = ""; if (argc > 0 && !js_to_cstr(J, ARG(0), t, sizeof t)) return 1; int r = media_can_play(t); *ret = jvs(X, r > 1 ? "probably" : r ? "maybe" : ""); return 0; }
static void media_methods(jsctx *X, jobj *o, uint32_t node) {
    if (dom_node_kind(X->d, node) != DOM_ELEMENT) return; const char *nm = dom_node_name(X->d, node); if (strcmp(nm, "video") && strcmp(nm, "audio")) return;
    js_define_native(X->J, o, "play", m_play, 0); js_define_native(X->J, o, "pause", m_pause, 0); js_define_native(X->J, o, "load", m_load, 0); js_define_native(X->J, o, "canPlayType", m_canPlayType, 1);
}
M(m_getElementsByTagName) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; *ret = make_list(X, LK_TAG, n, a); free(a); return 0; }
M(m_getElementsByClassName) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; *ret = make_list(X, LK_CLASS, n, a); free(a); return 0; }
M(m_getElementsByName) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; *ret = make_list(X, LK_NAME, n, a); free(a); return 0; }
static int query(jsctx *X, uint32_t n, jv arg, int first, jv *ret) {
    char *a; uint32_t l; if (!str_arg(X, arg, &a, &l)) return 1;
    vec v; vec_init(&v, MEM_JS); int ok = cs_query(X->d, a, l, n, first, &v); free(a);
    if (!ok) { vec_free(&v, 4); return err_dom(X->J, "SYNTAX_ERR"); }
    if (first) *ret = v.len ? W(X, *(uint32_t *)vec_at(&v, 4, 0)) : JV_NULL;
    else { jobj *r = js_array_new(X->J, 0); if (r) { *ret = jv_fromobj(r); for (uint32_t i = 0; i < v.len; i++) if (js_put_index(X->J, r, i, W(X, *(uint32_t *)vec_at(&v, 4, i)))) { vec_free(&v, 4); return 1; } } }
    vec_free(&v, 4); return 0;
}
M(m_querySelector) { BEGIN; SELFN; return query(X, n, ARG(0), 1, ret); }
M(m_querySelectorAll) { BEGIN; SELFN; return query(X, n, ARG(0), 0, ret); }
M(m_getElementById) { BEGIN; SELFN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; if (strlen(a) != l) { free(a); *ret = JV_NULL; return 0; } uint32_t found = 0; uint32_t root = dom_node_kind(X->d, n) == DOM_DOCUMENT_FRAGMENT ? n : dom_document_node(X->d);
    for (uint32_t q = next_in_doc(X, root, root); q; q = next_in_doc(X, q, root)) if (is_el(X, q)) { const char *id = attr(X, q, "id"); if (id && !strcmp(id, a)) { found = q; break; } }
    free(a); *ret = found ? W(X, found) : JV_NULL; return 0; }
int jsx_named(jsctx *X, const char *name, jv *out) {
    uint32_t root = dom_document_node(X->d);
    for (uint32_t q = next_in_doc(X, root, root); q; q = next_in_doc(X, q, root)) {
        if (!is_el(X, q)) continue;
        const char *id = attr(X, q, "id"), *nm = 0; uint16_t t = dom_node_atom(X->d, q);
        if (t == T_a || t == T_form || t == T_img || t == T_iframe || t == T_embed || t == T_object) nm = attr(X, q, "name");
        if ((id && !strcmp(id, name)) || (nm && !strcmp(nm, name))) { *out = W(X, q); return 1; }
    }
    return 0;
}
M(m_createElementNS) { BEGIN; char *u, *a; uint32_t ul, l; if (!str_arg(X, ARG(0), &u, &ul)) return 1; if (!str_arg(X, ARG(1), &a, &l)) { free(u); return 1; }
    uint32_t ns = !strcmp(u, "http://www.w3.org/2000/svg") ? DOM_NS_SVG : !strcmp(u, "http://www.w3.org/1998/Math/MathML") ? DOM_NS_MATHML : 0;
    uint32_t e = dom_create_element_ns(X->d, a, ns); free(u); free(a); *ret = e ? W(X, e) : JV_NULL;
    if (e && !ns && dom_node_atom(X->d, e) == T_script) { uint32_t *q = vec_push(&X->newscripts, 4); if (q) *q = e; } return 0; }
M(m_createElement) { BEGIN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; if (strlen(a) != l || !xml_name_ok(a)) { free(a); return err_dom(J, "INVALID_CHARACTER_ERR"); } uint32_t e = dom_create_element(X->d, a); free(a); *ret = e ? W(X, e) : JV_NULL; if (e && dom_node_atom(X->d, e) == T_script) { uint32_t *q = vec_push(&X->newscripts, 4); if (q) *q = e; } return 0; }
M(m_createTextNode) { BEGIN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; uint32_t e = dom_create_text(X->d, a); free(a); *ret = e ? W(X, e) : JV_NULL; return 0; }
M(m_createComment) { BEGIN; char *a; uint32_t l; if (!str_arg(X, ARG(0), &a, &l)) return 1; uint32_t e = dom_create_comment(X->d, a); free(a); *ret = e ? W(X, e) : JV_NULL; return 0; }
M(m_createDocumentFragment) { BEGIN; uint32_t e = dom_create_fragment(X->d); *ret = e ? W(X, e) : JV_NULL; return 0; }
M(m_focus) { BEGIN; SELFN; jsx_set_focus(X, n); return 0; }
M(m_blur) { BEGIN; SELFN; if (X->focus == n) jsx_set_focus(X, 0); return 0; }
M(m_click) { BEGIN; SELFN; jsx_dispatch(X, n, "click", 0, 0, 0, 0, 0); return 0; }
M(m_select) { BEGIN; (void)self; return 0; }
M(m_submit) { BEGIN; SELFN; page_submit_form(X->pg, n, 0); return 0; }
M(m_reset) { BEGIN; SELFN; jsx_form_reset(X, n); return 0; }
M(m_item) { BEGIN; (void)self; double dv; if (js_to_number(J, ARG(0), &dv)) return 1; jobj *o = jv_isobj(self) ? jv_obj(self) : 0; if (!o) return 0; jv r; js_get_index(J, o, (uint32_t)dv, &r); *ret = r; return 0; }
M(m_namedItem) { BEGIN; if (!jv_isobj(self)) return 0; jobj *o = jv_obj(self); jstr *k; if (js_to_string(J, ARG(0), &k)) return 1; jv r; js_get(J, o, js_intern(J, k), &r); *ret = r; return 0; }
M(m_insertRow) { BEGIN; SELFN; uint32_t t = tag_of(X, n); double idx = -1; if (argc > 0) js_to_number(J, ARG(0), &idx);
    uint32_t tr = dom_create_element(X->d, "tr"); uint32_t parent = n;
    if (t == T_table) { jlist l = { LK_ROWS, n, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data;
        if (idx >= 0 && (uint32_t)idx < v.len) { uint32_t ref = a[(uint32_t)idx]; dom_insert_before(X->d, dom_parent(X->d, ref), tr, ref); parent = 0; }
        else if (v.len) parent = dom_parent(X->d, a[v.len - 1]);
        else { uint32_t tb = child_tag(X, n, T_tbody); if (!tb) { tb = dom_create_element(X->d, "tbody"); dom_append(X->d, n, tb); } parent = tb; }
        vec_free(&v, sizeof(uint32_t)); }
    else { uint32_t ref = 0; if (idx >= 0) { int i = 0; for (uint32_t c = dom_first_child(X->d, n); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == T_tr) { if (i++ == (int)idx) { ref = c; break; } } } if (ref) { dom_insert_before(X->d, n, tr, ref); parent = 0; } }
    if (parent) dom_append(X->d, parent, tr); dirty(X); *ret = W(X, tr); return 0; }
M(m_deleteRow) { BEGIN; SELFN; double idx = -1; js_to_number(J, ARG(0), &idx); jlist l = { tag_of(X, n) == T_table ? LK_ROWS : LK_TRS, n, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data; int i = idx < 0 ? (int)v.len - 1 : (int)idx; if (i >= 0 && (uint32_t)i < v.len) { dom_remove(X->d, a[i]); dirty(X); } vec_free(&v, sizeof(uint32_t)); return 0; }
M(m_insertCell) { BEGIN; SELFN; double idx = -1; js_to_number(J, ARG(0), &idx); uint32_t td = dom_create_element(X->d, "td"); uint32_t ref = 0; if (idx >= 0) { int i = 0; for (uint32_t c = dom_first_child(X->d, n); c; c = dom_next_sibling(X->d, c)) if (tag_of(X, c) == T_td || tag_of(X, c) == T_th) { if (i++ == (int)idx) { ref = c; break; } } } if (ref) dom_insert_before(X->d, n, td, ref); else dom_append(X->d, n, td); dirty(X); *ret = W(X, td); return 0; }
M(m_deleteCell) { BEGIN; SELFN; double idx = -1; js_to_number(J, ARG(0), &idx); jlist l = { LK_CELLS, n, "" }; vec v; list_collect(X, &l, &v); uint32_t *a = (void *)v.data; int i = idx < 0 ? (int)v.len - 1 : (int)idx; if (i >= 0 && (uint32_t)i < v.len) { dom_remove(X->d, a[i]); dirty(X); } vec_free(&v, sizeof(uint32_t)); return 0; }
M(m_createTHead) { BEGIN; SELFN; uint32_t x = child_tag(X, n, T_thead); if (!x) { x = dom_create_element(X->d, "thead"); dom_prepend(X->d, n, x); dirty(X); } *ret = W(X, x); return 0; }
M(m_createTFoot) { BEGIN; SELFN; uint32_t x = child_tag(X, n, T_tfoot); if (!x) { x = dom_create_element(X->d, "tfoot"); dom_append(X->d, n, x); dirty(X); } *ret = W(X, x); return 0; }
M(m_createCaption) { BEGIN; SELFN; uint32_t x = child_tag(X, n, T_caption); if (!x) { x = dom_create_element(X->d, "caption"); dom_prepend(X->d, n, x); dirty(X); } *ret = W(X, x); return 0; }
M(m_selAdd) { BEGIN; SELFN; uint32_t o = jsx_node_of(X, ARG(0)); uint32_t ref = JV_TAGOF(ARG(1)) == JT_OBJ ? jsx_node_of(X, ARG(1)) : 0; if (!o) return 0; if (ref && dom_parent(X->d, ref)) dom_insert_before(X->d, dom_parent(X->d, ref), o, ref); else dom_append(X->d, n, o); dirty(X); return 0; }
M(m_selRemove) { BEGIN; SELFN; if (!argc) { if (dom_parent(X->d, n)) { dom_remove(X->d, n); dirty(X); jsx_ce_flush(X); } return 0; } double idx; if (js_to_number(J, ARG(0), &idx)) return 1; if (tag_of(X, n) != T_select) { uint32_t p = dom_parent(X->d, n); if (p) { dom_remove(X->d, n); dirty(X); } return 0; } vec v; select_options(X, n, &v); uint32_t *a = (void *)v.data; if (idx >= 0 && idx < v.len) { dom_remove(X->d, a[(uint32_t)idx]); dirty(X); } vec_free(&v, sizeof(uint32_t)); return 0; }
static void to_viewport(jsctx *X, uint32_t n, double r[4]) {
    for (uint32_t a = n; a && dom_node_kind(X->d, a) == DOM_ELEMENT; a = dom_composed_parent(X->d, a)) { const cstyle *c = page_cstyle(X->pg, a); if (c && c->position == POS_FIXED) return; }
    r[0] -= X->scroll_x / cs_zoom; r[1] -= X->scroll_y / cs_zoom;
}
M(m_getBoundingClientRect) { BEGIN; SELFN; page_sync(X->pg); double r[4] = { 0, 0, 0, 0 }; if (page_node_rect_css(X->pg, n, r)) to_viewport(X, n, r); jobj *o = js_obj_new(J, J->objproto, C_OBJECT);
    js_define_cstr(J, o, "x", jvn(r[0]), 0); js_define_cstr(J, o, "y", jvn(r[1]), 0); js_define_cstr(J, o, "left", jvn(r[0]), 0); js_define_cstr(J, o, "top", jvn(r[1]), 0); js_define_cstr(J, o, "right", jvn(r[0] + r[2]), 0); js_define_cstr(J, o, "bottom", jvn(r[1] + r[3]), 0); js_define_cstr(J, o, "width", jvn(r[2]), 0); js_define_cstr(J, o, "height", jvn(r[3]), 0); *ret = jv_fromobj(o); return 0; }
M(m_scrollIntoView) { BEGIN; SELFN; page_sync(X->pg); double r[4]; if (!page_node_rect_css(X->pg, n, r)) return 0;
    int at = 0;
    if (argc > 0 && JV_TAGOF(argv[0]) == JT_BOOL) at = js_to_boolean(argv[0]) ? 0 : 2;
    else if (argc > 0 && jv_isobj(argv[0])) { jv b; char *s; uint32_t l; if (js_get(J, jv_obj(argv[0]), js_intern_cstr(J, "block"), &b)) return 1;
        if (jv_isstr(b)) { if (!str_arg(X, b, &s, &l)) return 1; at = !strcmp(s, "center") ? 1 : !strcmp(s, "end") ? 2 : !strcmp(s, "nearest") ? 3 : 0; free(s); } }
    int vw, vh; page_viewport(X->pg, &vw, &vh); double y = r[1], top = X->scroll_y / cs_zoom;
    if (at == 1) y = r[1] - (vh - r[3]) / 2; else if (at == 2) y = r[1] + r[3] - vh;
    else if (at == 3) y = r[1] < top ? r[1] : r[1] + r[3] > top + vh ? r[1] + r[3] - vh : top;
    page_set_scroll(X->pg, X->scroll_x, y > 0 ? (int)(y * cs_zoom) : 0); return 0; }
M(m_toString_node) { BEGIN; SELFN; const char *nm = dom_node_kind(X->d, n) == DOM_ELEMENT ? dom_node_name(X->d, n) : "Node"; char b[96]; snprintf(b, sizeof b, "[object HTML%sElement]", nm); *ret = jvs(X, b); return 0; }
M(m_write) { BEGIN; (void)self; for (int i = 0; i < argc; i++) { char *s; uint32_t l; if (!str_arg(X, argv[i], &s, &l)) return 1; strbuf_append(&X->wbuf, s, l); free(s); } return 0; }
M(m_writeln) { BEGIN; if (m_write(J, self, argc, argv, ret)) return 1; strbuf_append(&X->wbuf, "\n", 1); return 0; }
M(m_docOpen) { BEGIN; (void)self; if (!X->in_script) { strbuf_truncate(&X->wbuf, 0); X->ready = 0; page_doc_open(X->pg); } return 0; }
M(m_docClose) { BEGIN; (void)self; if (!X->in_script) { page_doc_close(X->pg, strbuf_cstr(&X->wbuf), X->wbuf.len); strbuf_truncate(&X->wbuf, 0); } return 0; }
M(m_addEventListener) { BEGIN; return jsx_listen(X, self_node(X, self), ARG(0), ARG(1), ARG(2)); }
M(m_removeEventListener) { BEGIN; return jsx_unlisten(X, self_node(X, self), ARG(0), ARG(1), ARG(2)); }
M(m_attachEvent) { BEGIN; uint32_t n = self_node(X, self); jstr *ty; if (js_to_string(J, ARG(0), &ty)) return 1; char b[80]; char *s = jsx_tostr(X, ARG(0), 0); if (!s) return 1; snprintf(b, sizeof b, "%s", strncmp(s, "on", 2) ? s : s + 2); free(s); jsx_add_listener(X, n, js_intern(J, jsx_s(X, b)), ARG(1), 0, 1); *ret = JV_TRUE; return 0; }
M(m_detachEvent) { BEGIN; uint32_t n = self_node(X, self); char *s = jsx_tostr(X, ARG(0), 0); if (!s) return 1; char b[80]; snprintf(b, sizeof b, "%s", strncmp(s, "on", 2) ? s : s + 2); free(s); jsx_remove_listener(X, n, js_intern(J, jsx_s(X, b)), ARG(1), 0, 1); return 0; }
M(m_dispatchEvent) { BEGIN; uint32_t n = self_node(X, self); if (!jv_isobj(ARG(0))) return js_throw(J, 4, "Not an Event"); *ret = jv_bool(jsx_dispatch_event_obj(X, n, jv_obj(ARG(0)))); return 0; }
M(m_createEvent) { BEGIN; (void)self; char name[32] = ""; if (argc) { js_to_cstr(J, argv[0], name, sizeof name); for (char *c = name; *c; c++) *c = (char)tolower((unsigned char)*c); }
    if (!strcmp(name, "touchevent")) return err_dom(J, "NotSupportedError");
    jobj *e = jsx_make_event(X, "", 0, 0); jv map, p; size_t n = strlen(name); if (n && name[n - 1] == 's') name[n - 1] = 0;
    if (e && !js_get(J, J->keep, js_intern_cstr(J, "*evproto*"), &map) && jv_isobj(map) && !js_get(J, jv_obj(map), js_intern_cstr(J, name), &p) && jv_isobj(p)) e->proto = jv_obj(p);
    *ret = jv_fromobj(e); return 0; }
M(m_getComputedStyle) { BEGIN; (void)self; uint32_t n = jsx_node_of(X, ARG(0)); *ret = n ? make_style(X, n, 1) : JV_NULL; return 0; }

static int list_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = CTX(J); jlist *l = o->hdata; if (!l) return 0; uint32_t ix; vec v; int r = 0;
    if (key == J->a_length) { uint32_t cn; list_ref(X, l, &cn); *out = jvn(cn); return 1; }
    if (js_str_index(key, &ix)) { uint32_t cn; const uint32_t *ca = list_ref(X, l, &cn); *out = ix < cn ? W(X, ca[ix]) : JV_UNDEF; return 1; }
    char k[96]; keystr(key, k, sizeof k);
    if (!strcmp(k, "item") || !strcmp(k, "namedItem") || !strcmp(k, "toString") || !strcmp(k, "constructor") || !strcmp(k, "valueOf") || !strcmp(k, "hasOwnProperty")) return 0;
    if (l->kind == LK_OPTIONS && !strcmp(k, "selectedIndex")) { *out = jvn(select_index(X, l->root)); return 1; }
    list_collect(X, l, &v); uint32_t *a = (void *)v.data;
    for (uint32_t i = 0; i < v.len && !r; i++) { const char *id = attr(X, a[i], "id"), *nm = attr(X, a[i], "name"); if ((id && !strcmp(id, k)) || (nm && !strcmp(nm, k))) { *out = W(X, a[i]); r = 1; } }
    vec_free(&v, sizeof(uint32_t)); return r;
}
static int list_put(JS *J, jobj *o, jstr *key, jv val) {
    jsctx *X = CTX(J); jlist *l = o->hdata; if (!l || l->kind != LK_OPTIONS) return 0; uint32_t ix; vec v;
    if (key == J->a_length) { double dv; if (js_to_number(J, val, &dv)) return -1; list_collect(X, l, &v); uint32_t *a = (void *)v.data; for (uint32_t i = (uint32_t)(dv < 0 ? 0 : dv); i < v.len; i++) dom_remove(X->d, a[i]); vec_free(&v, sizeof(uint32_t)); dirty(X); return 1; }
    if (js_str_index(key, &ix)) { list_collect(X, l, &v); uint32_t *a = (void *)v.data; uint32_t nn = jsx_node_of(X, val);
        if (ix < v.len) { if (nn) dom_insert_before(X->d, dom_parent(X->d, a[ix]), nn, a[ix]); dom_remove(X->d, a[ix]); } else if (nn) dom_append(X->d, l->root, nn);
        vec_free(&v, sizeof(uint32_t)); dirty(X); return 1; }
    return 0;
}
static int list_has(JS *J, jobj *o, jstr *key) { jv t; return list_get(J, o, key, &t) > 0 && JV_TAGOF(t) != JT_UNDEF; }
static const jhost h_list = { list_get, list_put, list_has, 0, "HTMLCollection" };

static int style_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = CTX(J); uint32_t id = (uint32_t)(uintptr_t)o->hdata, n = id & 0x7fffffffu; int comp = id >> 31; char k[96], cn[96]; keystr(key, k, sizeof k);
    if (!strcmp(k, "toString") || !strcmp(k, "constructor") || !strcmp(k, "getPropertyValue") || !strcmp(k, "setProperty") || !strcmp(k, "removeProperty") || !strcmp(k, "item") || !strcmp(k, "valueOf")) return 0;
    if (!strcmp(k, "cssText")) { const char *v = attr(X, n, "style"); *out = jvs(X, v ? v : ""); return 1; }
    if (!strcmp(k, "length")) { decl_s d[64]; const char *v = attr(X, n, "style"); *out = jvn(v ? parse_style_attr(v, d, 64) : 0); return 1; }
    css_name(k, cn, sizeof cn);
    if (comp) { char b[160]; if (computed_value(X, n, cn, b, sizeof b)) { *out = jvs(X, b); return 1; } *out = jvs(X, ""); return 1; }
    decl_s d[64]; const char *v = attr(X, n, "style"); int cnt = v ? parse_style_attr(v, d, 64) : 0;
    for (int i = cnt - 1; i >= 0; i--) if (!strcmp(d[i].name, cn)) { *out = jvs(X, d[i].val); return 1; }
    *out = jvs(X, ""); return 1;
}
static int style_put(JS *J, jobj *o, jstr *key, jv val) {
    jsctx *X = CTX(J); uint32_t id = (uint32_t)(uintptr_t)o->hdata, n = id & 0x7fffffffu; if (id >> 31) return 1; char k[96], cn[96]; keystr(key, k, sizeof k);
    char *s; uint32_t sl; if (!str_arg(X, val, &s, &sl)) return -1;
    if (!strcmp(k, "cssText")) { jsx_set_attr(X, n, "style", s); free(s); return 1; }
    css_name(k, cn, sizeof cn); decl_s d[64]; const char *v = attr(X, n, "style"); int cnt = v ? parse_style_attr(v, d, 64) : 0; int found = 0;
    for (int i = 0; i < cnt; i++) if (!strcmp(d[i].name, cn)) { snprintf(d[i].val, sizeof d[i].val, "%s", s); found = 1; }
    if (!found && cnt < 64) { snprintf(d[cnt].name, sizeof d[cnt].name, "%.47s", cn); snprintf(d[cnt].val, sizeof d[cnt].val, "%s", s); cnt++; }
    free(s); write_style_attr(X, n, d, cnt); return 1;
}
static int style_has(JS *J, jobj *o, jstr *key) {
    (void)o; (void)J; char k[96], cn[96]; keystr(key, k, sizeof k);
    if (!strcmp(k, "cssText") || !strcmp(k, "length") || !strcmp(k, "cssFloat")) return 1;
    if (!strncmp(k, "webkit", 6) || !strncmp(k, "Webkit", 6) || !strncmp(k, "moz", 3) || !strncmp(k, "Moz", 3) || !strncmp(k, "ms", 2) || !strncmp(k, "-", 1)) return 0;
    css_name(k, cn, sizeof cn); return prop_lookup(cn) >= 0;
}
static const jhost h_style = { style_get, style_put, style_has, 0, "CSSStyleDeclaration" };
M(m_style_getPropertyValue) { BEGIN; if (!jv_isobj(self)) return 0; char *s; uint32_t l; if (!str_arg(X, ARG(0), &s, &l)) return 1; uint32_t id = (uint32_t)(uintptr_t)jv_obj(self)->hdata, n = id & 0x7fffffffu;
    if (id >> 31) { char b[160]; *ret = computed_value(X, n, s, b, sizeof b) ? jvs(X, b) : jvs(X, ""); free(s); return 0; }
    decl_s d[64]; const char *v = attr(X, n, "style"); int cnt = v ? parse_style_attr(v, d, 64) : 0; *ret = jvs(X, ""); for (int i = cnt - 1; i >= 0; i--) if (!strcasecmp(d[i].name, s)) { *ret = jvs(X, d[i].val); break; } free(s); return 0; }
M(m_style_setProperty) { BEGIN; if (!jv_isobj(self)) return 0; jobj *o = jv_obj(self); jstr *k = jsx_s(X, ""); char *s; uint32_t l; if (!str_arg(X, ARG(0), &s, &l)) return 1; (void)k;
    char cn[96]; snprintf(cn, sizeof cn, "%s", s); free(s); uint32_t id = (uint32_t)(uintptr_t)o->hdata, n = id & 0x7fffffffu; if (id >> 31) return 0; char *val; if (!str_arg(X, ARG(1), &val, &l)) return 1;
    decl_s d[64]; const char *v = attr(X, n, "style"); int cnt = v ? parse_style_attr(v, d, 64) : 0; int found = 0; for (int i = 0; i < cnt; i++) if (!strcasecmp(d[i].name, cn)) { snprintf(d[i].val, sizeof d[i].val, "%s", val); found = 1; }
    if (!found && cnt < 64) { snprintf(d[cnt].name, sizeof d[cnt].name, "%.47s", cn); snprintf(d[cnt].val, sizeof d[cnt].val, "%s", val); cnt++; } free(val); write_style_attr(X, n, d, cnt); return 0; }
M(m_style_removeProperty) { BEGIN; if (!jv_isobj(self)) return 0; jobj *o = jv_obj(self); char *s; uint32_t l; if (!str_arg(X, ARG(0), &s, &l)) return 1; uint32_t id = (uint32_t)(uintptr_t)o->hdata, n = id & 0x7fffffffu; if (id >> 31) { free(s); return 0; }
    decl_s d[64]; const char *v = attr(X, n, "style"); int cnt = v ? parse_style_attr(v, d, 64) : 0; *ret = jvs(X, ""); for (int i = 0; i < cnt; i++) if (!strcasecmp(d[i].name, s)) { *ret = jvs(X, d[i].val); d[i].val[0] = 0; } free(s); write_style_attr(X, n, d, cnt); return 0; }

static int node_has(JS *J, jobj *o, jstr *key) { jv t; return node_get(J, o, key, &t) > 0; }
static int n_value(JS *J, jv self, int argc, jv *argv, jv *ret) {
    jsctx *X = CTX(J); (void)self; uint32_t n = argc ? jsx_node_of(X, argv[0]) : 0; if (!n) return 0;
    if (argc > 1) { char *s; uint32_t sl; if (!str_arg(X, argv[1], &s, &sl)) return 1; set_control_value(X, n, s); free(s); return 0; }
    strbuf b; strbuf_init(&b, MEM_JS); control_value(X, n, &b); *ret = jvs(X, strbuf_cstr(&b)); strbuf_free(&b); return 0;
}
static int n_reflect_get(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)argc; (void)argv; jstr *key = jv_str(jv_obj(J->callee)->prim);
    if (jv_isobj(self) && jv_obj(self)->host == &h_node) { jsctx *X = CTX(J); int was = X->builtins_marked; X->builtins_marked = 0; int r = node_get(J, jv_obj(self), key, ret); X->builtins_marked = was; if (r < 0) return 1; }
    return 0;
}
static int n_reflect_set(JS *J, jv self, int argc, jv *argv, jv *ret) {
    jstr *key = jv_str(jv_obj(J->callee)->prim); (void)ret; jv v = argc ? argv[0] : JV_UNDEF;
    if (jv_isobj(self) && jv_obj(self)->host == &h_node) { jsctx *X = CTX(J); int was = X->builtins_marked; X->builtins_marked = 0; int r = node_put(J, jv_obj(self), key, v); X->builtins_marked = was; if (r < 0) return 1; if (!r) return js_define(J, jv_obj(self), key, v, 0); }
    return 0;
}
static int n_reflect(JS *J, jv self, int argc, jv *argv, jv *ret) {
    jsctx *X = CTX(J); (void)self; jstr *key; if (argc < 2 || !jv_isobj(argv[0])) return 0; if (js_to_string(J, argv[1], &key)) return 1; key = js_intern(J, key);
    if (!prop_code(X, key)) return 0;
    jobj *g = js_native_data(J, "get", n_reflect_get, 0, jv_fromstr(key)), *s = js_native_data(J, "set", n_reflect_set, 1, jv_fromstr(key));
    if (g && s) { js_define_accessor(J, jv_obj(argv[0]), key, jv_fromobj(g), 0, 0); js_define_accessor(J, jv_obj(argv[0]), key, jv_fromobj(s), 1, 0); *ret = JV_TRUE; }
    return 0;
}
void jsx_define_value(jsctx *X, jobj *nat) { js_define_native(X->J, nat, "value", n_value, 2); js_define_native(X->J, nat, "reflect", n_reflect, 2); }
static int node_put(JS *J, jobj *o, jstr *key, jv v) { int r = node_put_(J, o, key, v); if (r > 0) jsx_ce_flush(CTX(J)); return r; }
static const jhost h_node = { node_get, node_put, node_has, 0, "HTMLElement" };

void jsx_mark(JS *J) {
    jsctx *X = CTX(J); for (uint32_t i = 0; i < X->nwrap; i++) if (X->wrap[i]) js_gc_mark(J, jv_fromobj(X->wrap[i]));
    for (uint32_t i = 0; i < X->natoms; i++) if (X->atoms[i]) js_gc_mark(J, jv_fromstr(X->atoms[i]));
    for (int i = 0; i < JSX_NIFACE; i++) if (X->iface[i]) js_gc_mark(J, jv_fromobj(X->iface[i]));
    if (X->proto_xhr) js_gc_mark(J, jv_fromobj(X->proto_xhr));
    if (X->proto_tokens) js_gc_mark(J, jv_fromobj(X->proto_tokens)); if (X->proto_storage) js_gc_mark(J, jv_fromobj(X->proto_storage));
    js_gc_mark(J, jv_fromobj(X->proto_node)); js_gc_mark(J, jv_fromobj(X->proto_list)); js_gc_mark(J, jv_fromobj(X->proto_style)); js_gc_mark(J, jv_fromobj(X->proto_event));
    js_gc_mark(J, jv_fromobj(X->window)); js_gc_mark(J, jv_fromobj(X->location)); js_gc_mark(J, jv_fromobj(X->navigator)); js_gc_mark(J, jv_fromobj(X->history)); js_gc_mark(J, jv_fromobj(X->screen));
    jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) { js_gc_mark(J, ls[i].fn); js_gc_mark(J, ls[i].signal); if (ls[i].type) js_gc_mark(J, jv_fromstr(ls[i].type)); }
    jtimer *tm = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) { js_gc_mark(J, tm[i].fn); if (tm[i].code) js_gc_mark(J, jv_fromstr(tm[i].code)); }
    js_gc_mark(J, X->cur_event);
}
static void fin_hook(JS *J, jobj *o) { (void)J; if (o->host == &h_list) { free(o->hdata); o->hdata = 0; } else jsx_canvas_finalize(o); }

static void def(jsctx *X, jobj *proto, const char *name, jnative fn, int nargs) { js_define_native(X->J, proto, name, fn, (uint32_t)nargs); }
void jsx_init_dom(jsctx *X) {
    JS *J = X->J; init_props(X); J->mark_hook = jsx_mark; J->finalize_hook = fin_hook;
    X->proto_node = js_obj_new(J, J->objproto, C_OBJECT); X->proto_list = js_obj_new(J, J->objproto, C_OBJECT); X->proto_style = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *p = X->proto_node;
    def(X, p, "appendChild", m_appendChild, 1); def(X, p, "insertBefore", m_insertBefore, 2); def(X, p, "removeChild", m_removeChild, 1); def(X, p, "replaceChild", m_replaceChild, 2); def(X, p, "cloneNode", m_cloneNode, 1);
    def(X, p, "hasChildNodes", m_hasChildNodes, 0); def(X, p, "hasAttributes", m_hasAttributes, 0); def(X, p, "contains", m_contains, 1); def(X, p, "normalize", m_normalize, 0);
    def(X, p, "getAttribute", m_getAttribute, 1); def(X, p, "setAttribute", m_setAttribute, 2); def(X, p, "removeAttribute", m_removeAttribute, 1); def(X, p, "hasAttribute", m_hasAttribute, 1);
    def(X, p, "getElementsByTagName", m_getElementsByTagName, 1); def(X, p, "getElementsByName", m_getElementsByName, 1); def(X, p, "getElementsByClassName", m_getElementsByClassName, 1); def(X, p, "getElementById", m_getElementById, 1);
    def(X, p, "querySelector", m_querySelector, 1); def(X, p, "querySelectorAll", m_querySelectorAll, 1);
    def(X, p, "createElement", m_createElement, 1); def(X, p, "createElementNS", m_createElementNS, 2); def(X, p, "createTextNode", m_createTextNode, 1); def(X, p, "createComment", m_createComment, 1); def(X, p, "createDocumentFragment", m_createDocumentFragment, 0);
    def(X, p, "focus", m_focus, 0); def(X, p, "blur", m_blur, 0); def(X, p, "click", m_click, 0); def(X, p, "select", m_select, 0); def(X, p, "submit", m_submit, 0); def(X, p, "reset", m_reset, 0);
    def(X, p, "insertRow", m_insertRow, 1); def(X, p, "deleteRow", m_deleteRow, 1); def(X, p, "insertCell", m_insertCell, 1); def(X, p, "deleteCell", m_deleteCell, 1);
    def(X, p, "createTHead", m_createTHead, 0); def(X, p, "createTFoot", m_createTFoot, 0); def(X, p, "createCaption", m_createCaption, 0); def(X, p, "add", m_selAdd, 2); def(X, p, "remove", m_selRemove, 1);
    def(X, p, "getBoundingClientRect", m_getBoundingClientRect, 0); def(X, p, "scrollIntoView", m_scrollIntoView, 0); def(X, p, "toString", m_toString_node, 0);
    def(X, p, "write", m_write, 1); def(X, p, "writeln", m_writeln, 1); def(X, p, "open", m_docOpen, 0); def(X, p, "close", m_docClose, 0);
    def(X, p, "addEventListener", m_addEventListener, 3); def(X, p, "removeEventListener", m_removeEventListener, 3); def(X, p, "attachEvent", m_attachEvent, 2); def(X, p, "detachEvent", m_detachEvent, 2); def(X, p, "dispatchEvent", m_dispatchEvent, 1);
    def(X, p, "createEvent", m_createEvent, 1);
    def(X, X->proto_list, "item", m_item, 1); def(X, X->proto_list, "namedItem", m_namedItem, 1);
    def(X, X->proto_style, "getPropertyValue", m_style_getPropertyValue, 1); def(X, X->proto_style, "setProperty", m_style_setProperty, 3); def(X, X->proto_style, "removeProperty", m_style_removeProperty, 1);
    jsx_init_html5(X);
    jsx_init_canvas(X);
    jsx_init_interfaces(X, X->J->global);
    X->document = jsx_wrap(X, dom_document_node(X->d));
    js_define_cstr(J, J->global, "document", jv_fromobj(X->document), PF_DONTENUM);
    js_define_native(J, J->global, "getComputedStyle", m_getComputedStyle, 1);
}
