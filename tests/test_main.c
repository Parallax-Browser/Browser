#include "test.h"
#include "../core/ds.h"
#include "../core/unicode.h"
#include "es3_cases_run.h"
#include "../parse/tree.h"
#include "../embed/engine.h"
#include "../net/url.h"
#include "../parse/encoding.h"
#include "../parse/html.h"
#include "../dom/dom.h"
#include "../net/http.h"
#include "../net/cookie.h"
#include "../dom/events.h"
#include "../web/storage.h"
#include <string.h>
#include <stdio.h>
int t_pass, t_total;
void t_style_new(void); void t_image_new(void); void t_charset_new(void); void t_domjs_new(void); void t_layout_new(void);
static int g_fail;
static void area(const char *name, void (*fn)(void)) {
    int p0 = t_pass, t0 = t_total; fn();
    printf("%s,%d,%d\n", name, t_pass - p0, t_total - t0);
    if (t_pass - p0 != t_total - t0) g_fail = 1;
}
static void t_arena(void) {
    arena a; arena_init(&a, MEM_CORE, 4096);
    uint8_t *p = arena_alloc(&a, 100, 16);
    CHECK(p && ((uintptr_t)p % 16) == 0);
    for (int i = 0; i < 100; i++) CHECK(p[i] == 0);
    for (int i = 0; i < 1000; i++) CHECK(arena_alloc(&a, 64, 8) != 0);
    void *big = arena_alloc(&a, 100000, 8);
    CHECK(big != 0);
    size_t before = g_mem.cur[MEM_CORE];
    arena_reset(&a);
    CHECK(g_mem.cur[MEM_CORE] < before);
    uint8_t *q = arena_alloc(&a, 8, 8); CHECK(q && q[0] == 0);
    arena_free(&a);
    CHECK(g_mem.cur[MEM_CORE] == 0);
}
static void t_pool(void) {
    pool p; pool_init(&p, MEM_DOM, 32);
    uint32_t ids[500];
    for (int i = 0; i < 500; i++) { ids[i] = pool_alloc(&p); CHECK(ids[i] == (uint32_t)i + 1);
        *(uint32_t *)pool_get(&p, ids[i]) = (uint32_t)i * 7; }
    for (int i = 0; i < 500; i++) CHECK(*(uint32_t *)pool_get(&p, ids[i]) == (uint32_t)i * 7);
    pool_release(&p, ids[10]); pool_release(&p, ids[20]);
    uint32_t a = pool_alloc(&p), b = pool_alloc(&p);
    CHECK(a == ids[20] && b == ids[10]);
    pool_release(&p, a); pool_release(&p, a);
    CHECK(pool_alloc(&p) == a);
    CHECK(*(uint32_t *)pool_get(&p, a) == 0);
    pool_free(&p); CHECK(g_mem.cur[MEM_DOM] == 0);
}
static void t_vec(void) {
    vec v; vec_init(&v, MEM_CORE);
    for (uint32_t i = 0; i < 1000; i++) { uint32_t *x = vec_push(&v, 4); CHECK(x); *x = i; }
    CHECK(v.len == 1000);
    CHECK(*(uint32_t *)vec_at(&v, 4, 999) == 999);
    CHECK(vec_at(&v, 4, 1000) == 0);
    vec_free(&v, 4); CHECK(g_mem.cur[MEM_CORE] == 0);
}
static void t_map(void) {
    u32map m; u32map_init(&m, MEM_CORE);
    for (uint32_t i = 1; i <= 5000; i++) CHECK(u32map_put(&m, i, i * 3));
    uint32_t v = 0;
    for (uint32_t i = 1; i <= 5000; i++) CHECK(u32map_get(&m, i, &v) && v == i * 3);
    CHECK(!u32map_get(&m, 5001, &v));
    CHECK(!u32map_put(&m, 0, 1));
    u32map_put(&m, 42, 7); CHECK(u32map_get(&m, 42, &v) && v == 7 && m.count == 5000);
    u32map_free(&m); CHECK(g_mem.cur[MEM_CORE] == 0);
}
static void t_atoms(void) {
    atoms t; CHECK(atoms_init(&t, MEM_PARSE));
    uint32_t d = atom_intern(&t, "div", 3), s = atom_intern(&t, "span", 4);
    CHECK(d == 1 && s == 2 && atom_intern(&t, "div", 3) == d);
    char buf[16]; uint32_t ids[2000];
    for (int i = 0; i < 2000; i++) { int n = sprintf(buf, "tag-%d", i); ids[i] = atom_intern(&t, buf, (uint32_t)n); }
    for (int i = 0; i < 2000; i++) { int n = sprintf(buf, "tag-%d", i); CHECK(atom_intern(&t, buf, (uint32_t)n) == ids[i]); }
    uint32_t len; const char *p = atom_str(&t, d, &len);
    CHECK(p && len == 3 && !memcmp(p, "div", 3));
    CHECK(atom_intern(&t, "", 0) != 0);
    CHECK(atom_str(&t, 0, 0) == 0 && atom_str(&t, 99999, 0) == 0);
    CHECK(atoms_count(&t) == 2003);
    atoms_free(&t); CHECK(g_mem.cur[MEM_PARSE] == 0);
}
static void t_bitset(void) {
    bitset b; bitset_init(&b, MEM_CORE);
    bitset_set(&b, 3); bitset_set(&b, 65); bitset_set(&b, 3);
    CHECK(bitset_test(&b, 3)); CHECK(bitset_test(&b, 65));
    CHECK(!bitset_test(&b, 64)); CHECK(bitset_count(&b) == 2);
    bitset_clear(&b, 3); CHECK(!bitset_test(&b, 3)); CHECK(bitset_count(&b) == 1);
    bitset_resize(&b, 0); CHECK(bitset_count(&b) == 0);
    bitset_free(&b); CHECK(g_mem.cur[MEM_CORE] == 0);
}
static void t_strbuf(void) {
    strbuf b; strbuf_init(&b, MEM_CORE);
    CHECK(strbuf_append_cstr(&b, "hello")); CHECK(strbuf_append(&b, " world", 6));
    CHECK(!strcmp(strbuf_cstr(&b), "hello world"));
    strbuf_truncate(&b, 5); CHECK(!strcmp(strbuf_cstr(&b), "hello"));
    strbuf_free(&b); CHECK(g_mem.cur[MEM_CORE] == 0);
}
static void t_slab(void) {
    slab s; slab_init(&s, MEM_DOM, 16);
    uint32_t ids[200];
    for (uint32_t i = 0; i < 200; i++) {
        ids[i] = slab_alloc(&s); CHECK(ids[i] == i + 1);
        *(uint32_t *)slab_get(&s, ids[i]) = i * 7;
    }
    for (uint32_t i = 0; i < 200; i++) CHECK(*(uint32_t *)slab_get(&s, ids[i]) == i * 7);
    slab_release(&s, ids[10]); slab_release(&s, ids[20]);
    uint32_t a = slab_alloc(&s), b = slab_alloc(&s);
    CHECK(a == ids[20] && b == ids[10]);
    slab_release(&s, a); slab_release(&s, a);
    CHECK(slab_get(&s, a) == 0);
    slab_alloc(&s);
    slab_metrics m = slab_metrics_get(&s); CHECK(m.capacity >= 200 && m.high == 200);
    slab_free(&s); CHECK(g_mem.cur[MEM_DOM] == 0);
}
static void t_url(void) {
    url u; url_init(&u);
    CHECK(url_parse(&u, 0, "https://Example.COM:8443/a/b?q=hello%20world#part"));
    strbuf out; strbuf_init(&out, MEM_NET);
    CHECK(url_serialize(&u, &out));
    CHECK(!strcmp(strbuf_cstr(&out), "https://example.com:8443/a/b?q=hello%20world#part"));
    strbuf origin; strbuf_init(&origin, MEM_NET);
    CHECK(url_origin(&u, &origin)); CHECK(!strcmp(strbuf_cstr(&origin), "https://example.com:8443"));
    strbuf_free(&origin); strbuf_free(&out); url_free(&u);

    strbuf resolved; strbuf_init(&resolved, MEM_NET);
    CHECK(url_resolve("https://example.com/docs/page.html", "../img/pic.png", &resolved));
    CHECK(!strcmp(strbuf_cstr(&resolved), "https://example.com/img/pic.png"));
    strbuf_free(&resolved);

    url_params p; url_params_init(&p);
    CHECK(url_params_parse(&p, "a=hello+world&b=x%26y"));
    CHECK(url_params_size(&p) == 2);
    CHECK(!strcmp(url_params_get(&p, "a"), "hello world"));
    CHECK(!strcmp(url_params_get(&p, "b"), "x&y"));
    CHECK(url_params_set(&p, "a", "new value"));
    strbuf ps; strbuf_init(&ps, MEM_NET);
    CHECK(url_params_serialize(&p, &ps));
    CHECK(!strcmp(strbuf_cstr(&ps), "a=new%20value&b=x%26y"));
    strbuf_free(&ps); url_params_free(&p);
    CHECK(mem_total() == 0);
}
static void t_encoding(void) {
    strbuf out; strbuf_init(&out, MEM_PARSE);
    const uint8_t utf8[] = {'A', 0xc3, 0xb6, 0xe2, 0x82, 0xac};
    CHECK(enc_decode(utf8, sizeof utf8, ENC_UTF8, &out));
    CHECK(!strcmp(strbuf_cstr(&out), "A\xc3\xb6\xe2\x82\xac"));
    strbuf_free(&out); strbuf_init(&out, MEM_PARSE);

    const uint8_t bad[] = {0xc0, 0xaf, 0xe2, 0x82, 0x41};
    CHECK(enc_decode(bad, sizeof bad, ENC_UTF8, &out));
    CHECK(out.len >= 10);
    strbuf_free(&out); strbuf_init(&out, MEM_PARSE);

    const uint8_t utf16[] = {0xff,0xfe,'O',0,'K',0,' ',0,0x00,0xd8,0x00,0xdc};
    CHECK(enc_sniff(utf16, sizeof utf16) == ENC_UTF16LE);
    CHECK(enc_decode(utf16, sizeof utf16, ENC_UTF16LE, &out));
    CHECK(!strcmp(strbuf_cstr(&out), "OK 𐀀"));
    strbuf_free(&out); strbuf_init(&out, MEM_PARSE);

    const uint8_t cp[] = {0x80, 0xe4};
    CHECK(enc_decode(cp, sizeof cp, ENC_WINDOWS1252, &out));
    CHECK(!strcmp(strbuf_cstr(&out), "\xe2\x82\xac\xc3\xa4"));
    strbuf_free(&out); strbuf_init(&out, MEM_PARSE);

    strbuf src; strbuf_init(&src, MEM_PARSE);
    strbuf_append_cstr(&src, "A€");
    strbuf bytes; strbuf_init(&bytes, MEM_PARSE);
    CHECK(enc_encode(&src, ENC_UTF16LE, &bytes));
    CHECK(bytes.len == 6 && bytes.data[0] == 0xff && bytes.data[1] == 0xfe);
    CHECK(bytes.data[2] == 'A' && bytes.data[3] == 0);
    strbuf_free(&bytes); strbuf_free(&src); strbuf_free(&out);
}
typedef struct {
    const char *name;
    const char *utf8;
} html4_entity_test;
static const html4_entity_test html4_entity_tests[] = {
#include "entity_vectors.inc"
};
static int html_tokens_equal(const html_tokenizer *a, const html_tokenizer *b) {
    uint32_t count = html_token_count(a);
    if (count != html_token_count(b)) return 0;
    for (uint32_t i = 0; i < count; i++) {
        html_token *x = html_token_at((html_tokenizer *)a, i);
        html_token *y = html_token_at((html_tokenizer *)b, i);
        if (!x || !y || x->type != y->type || x->self_closing != y->self_closing ||
            strcmp(strbuf_cstr(&x->text), strbuf_cstr(&y->text)) ||
            strcmp(strbuf_cstr(&x->name), strbuf_cstr(&y->name)) ||
            x->attrs.len != y->attrs.len) return 0;
        for (uint32_t j = 0; j < x->attrs.len; j++) {
            html_attr *xa = vec_at(&x->attrs, sizeof(html_attr), j);
            html_attr *ya = vec_at(&y->attrs, sizeof(html_attr), j);
            if (strcmp(strbuf_cstr(&xa->name), strbuf_cstr(&ya->name)) ||
                strcmp(strbuf_cstr(&xa->value), strbuf_cstr(&ya->value))) return 0;
        }
    }
    return 1;
}
static int ent_run(const char *in, int split, int want_attr, char *out, uint32_t cap) {
    html_tokenizer tk; uint32_t n = (uint32_t)strlen(in), o = 0;
    if (!html_tokenizer_init(&tk)) return 0;
    uint32_t cut = split < 0 ? n : (uint32_t)split;
    html_tokenizer_feed(&tk, in, cut); if (cut < n) html_tokenizer_feed(&tk, in + cut, n - cut);
    html_tokenizer_finish(&tk);
    for (uint32_t i = 0; i < html_token_count(&tk); i++) {
        html_token *x = html_token_at(&tk, i);
        const strbuf *b = 0;
        if (!want_attr && x->type == HTML_TOKEN_TEXT) b = &x->text;
        if (want_attr && x->type == HTML_TOKEN_START_TAG && x->attrs.len) b = &((html_attr *)vec_at(&x->attrs, sizeof(html_attr), 0))->value;
        if (b && o + b->len < cap) { memcpy(out + o, b->data, b->len); o += b->len; }
    }
    out[o] = 0; html_tokenizer_free(&tk); return 1;
}
static int ent_is(const char *in, int attr, const char *want) {
    char a[64], b[64];
    int ok = ent_run(in, -1, attr, a, sizeof a) && !strcmp(a, want);
    for (int s = 1; s < (int)strlen(in); s++) ok = ok && ent_run(in, s, attr, b, sizeof b) && !strcmp(b, want);
    return ok;
}
static void t_entities_spec(void) {
    CHECK(ent_is("&copy 1", 0, "\xc2\xa9 1"));
    CHECK(ent_is("&amp", 0, "&"));
    CHECK(ent_is("&notit; x", 0, "\xc2\xac" "it; x"));
    CHECK(ent_is("&notin; x", 0, "\xe2\x88\x89 x"));
    CHECK(ent_is("&ampx", 0, "&x"));
    CHECK(ent_is("&NotEqualTilde;", 0, "\xe2\x89\x82\xcc\xb8"));
    CHECK(ent_is("&bne;", 0, "=\xe2\x83\xa5"));
    CHECK(ent_is("&zzz; &#65;", 0, "&zzz; A"));
    CHECK(ent_is("&hearts", 0, "&hearts"));
    CHECK(ent_is("<p a=\"&copy=1\">", 1, "&copy=1"));
    CHECK(ent_is("<p a=\"&copyx\">", 1, "&copyx"));
    CHECK(ent_is("<p a=\"&copy;x\">", 1, "\xc2\xa9x"));
    CHECK(ent_is("<p a=\"&copy x\">", 1, "\xc2\xa9 x"));
    CHECK(ent_is("<p a='&amp'>", 1, "&"));
    CHECK(ent_is("&#150;&#x93;&#128;", 0, "\xe2\x80\x93\xe2\x80\x9c\xe2\x82\xac"));
    CHECK(ent_is("&#0;&#xD800;&#x110000;", 0, "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd"));
    CHECK(ent_is("&#65", 0, "A")); CHECK(ent_is("&#x;", 0, "&#x;")); CHECK(ent_is("&#;", 0, "&#;"));
}
static void t_html(void) {
    html_tokenizer t;
    CHECK(html_tokenizer_init(&t));
    const char *doc = "<!DOCTYPE html><DIV id=\"main\" class='box' disabled id=\"later\"><p>A &amp; &copy; B &#65;</p><p>&weierp;&there4;&OElig;</p><!-- hi --><br/>";
    CHECK(html_tokenizer_feed(&t, doc, (uint32_t)strlen(doc)));
    CHECK(html_tokenizer_finish(&t));
    CHECK(html_token_count(&t) >= 7);

    html_token *div = 0;
    for (uint32_t i = 0; i < html_token_count(&t); i++) {
        html_token *x = html_token_at(&t, i);
        if (x->type == HTML_TOKEN_START_TAG && !strcmp(strbuf_cstr(&x->name), "div")) { div = x; break; }
    }
    CHECK(div && div->type == HTML_TOKEN_START_TAG);
    CHECK(!strcmp(strbuf_cstr(&div->name), "div"));
    CHECK(div->attrs.len == 3);
    html_attr *id = vec_at(&div->attrs, sizeof(html_attr), 0);
    CHECK(id && !strcmp(strbuf_cstr(&id->name), "id"));
    CHECK(!strcmp(strbuf_cstr(&id->value), "main"));

    int found_amp = 0, found_comment = 0, found_br = 0, found_html4_entities = 0;
    for (uint32_t i = 0; i < html_token_count(&t); i++) {
        html_token *x = html_token_at(&t, i);
        if (x->type == HTML_TOKEN_TEXT && strstr(strbuf_cstr(&x->text), "A & © B A")) found_amp = 1;
        if (x->type == HTML_TOKEN_TEXT && !strcmp(strbuf_cstr(&x->text), "℘∴Œ")) found_html4_entities = 1;
        if (x->type == HTML_TOKEN_COMMENT && !strcmp(strbuf_cstr(&x->text), " hi ")) found_comment = 1;
        if (x->type == HTML_TOKEN_START_TAG && !strcmp(strbuf_cstr(&x->name), "br")) found_br = x->self_closing;
    }
    CHECK(found_amp); CHECK(found_comment); CHECK(found_br); CHECK(found_html4_entities);
    html_tokenizer_free(&t);

    html_tokenizer split;
    CHECK(html_tokenizer_init(&split));
    CHECK(html_tokenizer_feed(&split, "<p title=\"&co", 13));
    CHECK(html_tokenizer_feed(&split, "py;\">&co", 8));
    CHECK(html_tokenizer_feed(&split, "py;</p>", 7));
    CHECK(html_tokenizer_finish(&split));
    int split_attr = 0, split_text = 0;
    for (uint32_t i = 0; i < html_token_count(&split); i++) {
        html_token *x = html_token_at(&split, i);
        if (x->type == HTML_TOKEN_START_TAG && !strcmp(strbuf_cstr(&x->name), "p")) {
            html_attr *title = vec_at(&x->attrs, sizeof(html_attr), 0);
            split_attr = title && !strcmp(strbuf_cstr(&title->value), "\xc2\xa9");
        }
        if (x->type == HTML_TOKEN_TEXT &&
            !strcmp(strbuf_cstr(&x->text), "\xc2\xa9")) split_text = 1;
    }
    CHECK(split_attr); CHECK(split_text);
    html_tokenizer_free(&split);

    html_tokenizer numeric_split;
    CHECK(html_tokenizer_init(&numeric_split));
    CHECK(html_tokenizer_feed(&numeric_split, "<p>&#x4", 7));
    CHECK(html_tokenizer_feed(&numeric_split, "1;</p>", 6));
    CHECK(html_tokenizer_finish(&numeric_split));
    int numeric_text = 0;
    for (uint32_t i = 0; i < html_token_count(&numeric_split); i++) {
        html_token *x = html_token_at(&numeric_split, i);
        if (x->type == HTML_TOKEN_TEXT &&
            !strcmp(strbuf_cstr(&x->text), "A")) numeric_text = 1;
    }
    CHECK(numeric_text);
    html_tokenizer_free(&numeric_split);

    strbuf entity_input, entity_expected;
    strbuf_init(&entity_input, MEM_PARSE);
    strbuf_init(&entity_expected, MEM_PARSE);
    int entity_data_ok = 1;
    for (uint32_t i = 0; i < sizeof html4_entity_tests / sizeof html4_entity_tests[0]; i++) {
        const html4_entity_test *entity = &html4_entity_tests[i];
        if (!strbuf_append_cstr(&entity_input, "&") ||
            !strbuf_append_cstr(&entity_input, entity->name) ||
            !strbuf_append_cstr(&entity_input, ";") ||
            !strbuf_append_cstr(&entity_expected, entity->utf8)) {
            entity_data_ok = 0;
            break;
        }
    }
    CHECK(entity_data_ok);
    html_tokenizer all_entities;
    CHECK(html_tokenizer_init(&all_entities));
    CHECK(html_tokenizer_feed(&all_entities, strbuf_cstr(&entity_input), entity_input.len));
    CHECK(html_tokenizer_finish(&all_entities));
    int all_entities_match = 0;
    for (uint32_t i = 0; i < html_token_count(&all_entities); i++) {
        html_token *x = html_token_at(&all_entities, i);
        if (x->type == HTML_TOKEN_TEXT && x->text.len == entity_expected.len &&
            !memcmp(x->text.data, entity_expected.data, entity_expected.len)) {
            all_entities_match = 1;
        }
    }
    CHECK(all_entities_match);
    html_tokenizer_free(&all_entities);
    strbuf_free(&entity_input);
    strbuf_free(&entity_expected);

    html_tokenizer raw;
    CHECK(html_tokenizer_init(&raw));
    const char *raw_prefix = "<textarea><b>&amp;</text";
    const char *raw_suffix = "area><title>A &copy;</title><script>a < b && c</script><script>tail";
    CHECK(html_tokenizer_feed(&raw, raw_prefix, (uint32_t)strlen(raw_prefix)));
    CHECK(html_tokenizer_feed(&raw, raw_suffix, (uint32_t)strlen(raw_suffix)));
    CHECK(html_tokenizer_finish(&raw));
    int textarea_text = 0, title_text = 0, script_text = 0, eof_script_text = 0;
    for (uint32_t i = 0; i < html_token_count(&raw); i++) {
        html_token *x = html_token_at(&raw, i);
        if (x->type != HTML_TOKEN_TEXT) continue;
        const char *text = strbuf_cstr(&x->text);
        if (!strcmp(text, "<b>&")) textarea_text = 1;
        if (!strcmp(text, "A \xc2\xa9")) title_text = 1;
        if (!strcmp(text, "a < b && c")) script_text = 1;
        if (!strcmp(text, "tail")) eof_script_text = 1;
    }
    CHECK(textarea_text); CHECK(title_text); CHECK(script_text); CHECK(eof_script_text);
    html_tokenizer_free(&raw);

    const char *partition_markup =
        "<!DOCTYPE html><!--cut--><p ID='a&amp;b'>A &copy; &#x41;</p>"
        "<textarea><b>&amp;</textarea><script>x < y</script>";
    uint32_t partition_len = (uint32_t)strlen(partition_markup);
    html_tokenizer reference;
    int reference_init = html_tokenizer_init(&reference);
    int reference_ok = reference_init &&
        html_tokenizer_feed(&reference, partition_markup, partition_len) &&
        html_tokenizer_finish(&reference);
    CHECK(reference_ok);
    if (reference_ok) {
        for (uint32_t cut = 0; cut <= partition_len; cut++) {
            html_tokenizer partitioned;
            int partition_init = html_tokenizer_init(&partitioned);
            int partition_ok = partition_init;
            if (partition_ok) {
                partition_ok = html_tokenizer_feed(&partitioned, partition_markup, cut) &&
                    html_tokenizer_feed(&partitioned, partition_markup + cut,
                                        partition_len - cut) &&
                    html_tokenizer_finish(&partitioned);
            }
            CHECK(partition_ok && html_tokens_equal(&reference, &partitioned));
            if (partition_init) html_tokenizer_free(&partitioned);
        }
    }
    if (reference_init) {
        html_tokenizer_free(&reference);
    }
}
static int g_event_calls;
static void t_event_callback(dom_document*d,uint32_t target,const char*type,void*user){
    (void)d;(void)target;(void)type;(void)user;g_event_calls++;
}
static void t_dom(void) {
    CHECK(sizeof(dom_node)==32);
    dom_document d;
    CHECK(dom_init(&d));
    uint32_t doc=dom_document_node(&d);
    uint32_t html=dom_create_element(&d,"HTML");
    uint32_t body=dom_create_element(&d,"Body");
    uint32_t div=dom_create_element(&d,"DIV");
    CHECK(dom_append(&d,doc,html));
    CHECK(dom_append(&d,html,body));
    CHECK(dom_append(&d,body,div));
    CHECK(dom_set_attribute(&d,div,"ID","main"));
    CHECK(dom_set_attribute(&d,div,"CLASS","box"));
    CHECK(!strcmp(dom_get_attribute(&d,div,"id"),"main"));
    uint32_t text1=dom_create_text(&d,"Hello ");
    uint32_t text2=dom_create_text(&d,"world");
    CHECK(dom_append(&d,div,text1));
    CHECK(dom_append(&d,div,text2));
    CHECK(dom_normalize(&d,div)==1);
    CHECK(dom_child_count(&d,div)==1);
    CHECK(!strcmp(dom_node_text(&d,dom_first_child(&d,div)),"Hello world"));
    g_event_calls=0;
    CHECK(dom_add_event_listener(&d,body,"click",t_event_callback,0,1,0,0));
    CHECK(dom_add_event_listener(&d,div,"click",t_event_callback,0,0,1,0));
    CHECK(dom_dispatch_event(&d,div,"click",1,0)==2);
    CHECK(g_event_calls==2);
    CHECK(dom_dispatch_event(&d,div,"click",1,0)==1);
    strbuf out;strbuf_init(&out,MEM_DOM);
    CHECK(dom_serialize(&d,doc,&out));
    CHECK(!strcmp(strbuf_cstr(&out),"<html><body><div id=\"main\" class=\"box\">Hello world</div></body></html>"));
    dom_remove_attribute(&d,div,"id");
    CHECK(dom_get_attribute(&d,div,"id")==0);
    dom_remove(&d,div);
    CHECK(dom_parent(&d,div)==0);
    strbuf_free(&out);

    html_tokenizer ht;
    CHECK(html_tokenizer_init(&ht));
    const char *html_doc="<p id=\"x\">Hi &amp; bye</p>";
    CHECK(html_tokenizer_feed(&ht,html_doc,(uint32_t)strlen(html_doc)));
    CHECK(html_tokenizer_finish(&ht));
    dom_free(&d);
    CHECK(dom_init(&d));
    CHECK(dom_build_html(&d,&ht));
    strbuf htmlout;strbuf_init(&htmlout,MEM_DOM);
    CHECK(dom_serialize(&d,dom_document_node(&d),&htmlout));
    CHECK(strstr(strbuf_cstr(&htmlout),"<p id=\"x\">Hi &amp; bye</p>")!=0);
    strbuf_free(&htmlout); html_tokenizer_free(&ht);
    dom_free(&d);
    CHECK(mem_total()==0);
}
static void t_http(void) {
    strbuf req;strbuf_init(&req,MEM_NET);
    CHECK(http_request_build("GET","/index.html","example.com","Accept: text/html\r\n",&req));
    CHECK(strstr(strbuf_cstr(&req),"GET /index.html HTTP/1.1\r\n"));
    CHECK(strstr(strbuf_cstr(&req),"Host: example.com\r\n"));
    CHECK(strstr(strbuf_cstr(&req),"Accept: text/html\r\n\r\n"));
    strbuf_free(&req);

    const uint8_t raw[]=
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 11\r\n"
        "Content-Type: text/plain\r\n"
        "Location: /next\r\n"
        "Connection: keep-alive\r\n\r\n"
        "hello world";
    http_response r;http_response_init(&r);
    CHECK(http_response_parse(&r,raw,sizeof raw-1));
    CHECK(r.status==200&&r.content_length==11&&r.keep_alive);
    CHECK(!strcmp(strbuf_cstr(&r.reason),"OK"));
    CHECK(!strcmp(strbuf_cstr(&r.body),"hello world"));
    CHECK(!strcmp(http_response_header(&r,"content-type"),"text/plain"));
    http_response_free(&r);

    const uint8_t chunked[]=
        "HTTP/1.1 200 Chunked\r\n"
        "Transfer-Encoding: chunked\r\n\r\n"
        "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n";
    http_response c;http_response_init(&c);
    CHECK(http_response_parse(&c,chunked,sizeof chunked-1));
    CHECK(c.chunked&&c.status==200);
    CHECK(!strcmp(strbuf_cstr(&c.body),"hello world"));
    http_response_free(&c);
    CHECK(mem_total()==0);
}
static void t_cookie(void){
    cookie c;CHECK(cookie_parse_set_cookie(&c,"session=abc; Path=/; Domain=example.com; Secure; HttpOnly; SameSite=Strict","example.com","/"));
    CHECK(!strcmp(strbuf_cstr(&c.name),"session"));
    CHECK(!strcmp(strbuf_cstr(&c.value),"abc"));
    CHECK(c.secure&&c.http_only&&c.same_site==2);
    cookie_jar j;cookie_jar_init(&j);CHECK(cookie_jar_set(&j,&c));
    url u;url_init(&u);CHECK(url_parse(&u,0,"https://example.com/docs/page"));
    strbuf header;strbuf_init(&header,MEM_NET);
    CHECK(cookie_jar_build_header(&j,&u,1,&header));
    CHECK(!strcmp(strbuf_cstr(&header),"session=abc"));
    strbuf_truncate(&header,0);
    CHECK(cookie_jar_build_header(&j,&u,0,&header)&&header.len==0);
    strbuf_free(&header);url_free(&u);cookie_free(&c);cookie_jar_free(&j);
}
static int g_xhr_load;
static void t_xhr_load(void*user){(void)user;g_xhr_load++;}
static int g_fetch_ok,g_fetch_status;
static void t_fetch_callback(int ok,uint16_t status,const char*text,void*user){
    (void)text;(void)user;g_fetch_ok=ok;g_fetch_status=status;
}
static uint32_t test_crc32(const uint8_t*b,uint32_t n){
    uint32_t c=0xffffffffu;
    for(uint32_t i=0;i<n;i++){c^=b[i];for(int k=0;k<8;k++)c=(c>>1)^((c&1)?0xedb88320u:0);}
    return c^0xffffffffu;
}
static uint32_t test_put32(uint8_t*b,uint32_t v){
    b[0]=(uint8_t)(v>>24);b[1]=(uint8_t)(v>>16);b[2]=(uint8_t)(v>>8);b[3]=(uint8_t)v;return 4;
}
static int g_timer_calls;
static void t_timer_callback(void*user){(void)user;g_timer_calls++;}
static void t_storage(void){
    web_storage s;web_storage_init(&s,32);
    web_storage_change ch;
    CHECK(web_storage_set(&s,"theme","dark",&ch));
    CHECK(!strcmp(web_storage_get(&s,"theme"),"dark"));
    CHECK(web_storage_length(&s)==1&&!strcmp(web_storage_key(&s,0),"theme"));
    CHECK(web_storage_set(&s,"theme","light",&ch));
    CHECK(!strcmp(web_storage_get(&s,"theme"),"light"));
    CHECK(web_storage_set(&s,"lang","en",&ch));
    CHECK(!web_storage_set(&s,"oversized","XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX",&ch));
    CHECK(web_storage_remove(&s,"theme",&ch));
    CHECK(web_storage_get(&s,"theme")==0);
    web_storage_set(&s,"a","1",0);web_storage_clear(&s);
    CHECK(web_storage_length(&s)==0&&s.used_bytes==0);
    web_storage_free(&s);
}
static void t_html4_tree(void){
    dom_document d;CHECK(dom_init(&d));
    html_tokenizer t;CHECK(html_tokenizer_init(&t));
    const char*html="<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://www.w3.org/TR/html4/strict.dtd\"><html><head><title>Demo</title></head><body><p>Hello<ul><li>One<li>Two</ul><table><tr><td>A<td>B</table><select><option>first<option>second</select><select><optgroup><option>group one<optgroup><option>group two</select></body></html>";
    CHECK(html_tokenizer_feed(&t,html,(uint32_t)strlen(html)));
    CHECK(html_tokenizer_finish(&t));
    CHECK(dom_build_html(&d,&t));
    strbuf out;strbuf_init(&out,MEM_DOM);
    CHECK(dom_serialize(&d,dom_document_node(&d),&out));
    CHECK(dom_node_kind(&d,dom_first_child(&d,dom_document_node(&d)))==DOM_DOCUMENT_TYPE);
    CHECK(!strcmp(dom_node_name(&d,dom_first_child(&d,dom_document_node(&d))),"html"));
    CHECK(strstr(strbuf_cstr(&out),"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\""));
    strbuf public_id,system_id;
    strbuf_init(&public_id,MEM_DOM);strbuf_init(&system_id,MEM_DOM);
    CHECK(dom_doctype_identifiers(&d,dom_first_child(&d,dom_document_node(&d)),&public_id,&system_id));
    CHECK(!strcmp(strbuf_cstr(&public_id),"-//W3C//DTD HTML 4.01//EN"));
    CHECK(!strcmp(strbuf_cstr(&system_id),"http://www.w3.org/TR/html4/strict.dtd"));
    strbuf_free(&public_id);strbuf_free(&system_id);
    CHECK(strstr(strbuf_cstr(&out),"<html><head><title>Demo</title></head><body>"));
    CHECK(strstr(strbuf_cstr(&out),"<p>Hello</p><ul>"));
    CHECK(strstr(strbuf_cstr(&out),"<table><tbody><tr><td>A</td><td>B</td></tr></tbody></table>"));
    CHECK(strstr(strbuf_cstr(&out),"<select><option>first</option><option>second</option></select>"));
    CHECK(strstr(strbuf_cstr(&out),"<select><optgroup><option>group one</option></optgroup><optgroup><option>group two</option></optgroup></select>"));
    CHECK(d.quirks == 0);
    CHECK(!d.frameset);
    strbuf_free(&out);html_tokenizer_free(&t);dom_free(&d);

    {
        dom_document fd;CHECK(dom_init(&fd));
        const char *fh="<html><head><title>x</title></head><frameset cols=\"*,*\"><frame src=a><frame src=b><noframes>fallback</noframes></frameset></html>";
        CHECK(html_parse_utf8(&fd,fh,(uint32_t)strlen(fh)));
        strbuf fo;strbuf_init(&fo,MEM_DOM);CHECK(dom_serialize(&fd,dom_document_node(&fd),&fo));
        CHECK(!strcmp(strbuf_cstr(&fo),"<html><head><title>x</title></head><frameset cols=\"*,*\"><frame src=\"a\"><frame src=\"b\"><noframes>fallback</noframes></frameset></html>"));
        CHECK(fd.frameset);
        strbuf_free(&fo);dom_free(&fd);
        dom_document bd;CHECK(dom_init(&bd));
        const char *bh="<body>text<frameset><frame></frameset>";
        CHECK(html_parse_utf8(&bd,bh,(uint32_t)strlen(bh)));
        strbuf bo;strbuf_init(&bo,MEM_DOM);CHECK(dom_serialize(&bd,dom_document_node(&bd),&bo));
        CHECK(strstr(strbuf_cstr(&bo),"<body>text</body>") && !bd.frameset);
        strbuf_free(&bo);dom_free(&bd);
    }

    dom_document implicit;CHECK(dom_init(&implicit));
    html_tokenizer t2;CHECK(html_tokenizer_init(&t2));
    const char *implicit_html="<title>auto</title><p>first<div>second</div><p>third</p><p>one</unknown>two</p><ul><li>outer<ul><li>inner</ul></ul><dl><dt>term<dd>meaning<dt>next</dl><table><thead><tr><th>head</table><table><td>cell</table><table><colgroup><col><caption>caption</caption><tbody><tr><td>col-cell</table>";
    CHECK(html_tokenizer_feed(&t2,implicit_html,(uint32_t)strlen(implicit_html)));
    CHECK(html_tokenizer_finish(&t2));
    CHECK(dom_build_html(&implicit,&t2));
    strbuf implicit_out;strbuf_init(&implicit_out,MEM_DOM);
    CHECK(dom_serialize(&implicit,dom_document_node(&implicit),&implicit_out));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<html><head><title>auto</title></head><body><p>first"));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<p>first</p><div>second</div><p>third</p><p>onetwo</p>"));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<ul><li>outer<ul><li>inner</li></ul></li></ul>"));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<dl><dt>term</dt><dd>meaning</dd><dt>next</dt></dl>"));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<table><thead><tr><th>head</th></tr></thead></table><table><tbody><tr><td>cell</td></tr></tbody></table>"));
    CHECK(strstr(strbuf_cstr(&implicit_out),"<table><colgroup><col></colgroup><caption>caption</caption><tbody><tr><td>col-cell</td></tr></tbody></table>"));
    strbuf_free(&implicit_out);html_tokenizer_free(&t2);dom_free(&implicit);
}
static void t_engine(void) {
    engine_config c; memset(&c, 0, sizeof c);
    CHECK(engine_create(&c) == 0);
    c.abi_version = ENGINE_ABI_VERSION; c.width = 800; c.height = 600;
    engine *e = engine_create(&c); CHECK(e);
    CHECK(engine_tick(e) == 0);
    CHECK(engine_load_url(e, "about:blank"));
    CHECK(engine_tick(e) == 1 && engine_tick(e) == 0);
    engine_resize(e, 320, 240);
    engine_destroy(e);
    CHECK(mem_total() == 0);
    c.mem_limit = 1; e = engine_create(&c); CHECK(e && !engine_load_url(e, "http://x/")); engine_destroy(e);
}
static void t_unicode(void) {
    CHECK(uni_checksum() == uni_expected_checksum());
    CHECK(uni_category('A') == UNI_Lu); CHECK(uni_category('a') == UNI_Ll);
    CHECK(uni_category('5') == UNI_Nd); CHECK(uni_category(' ') == UNI_Zs);
    CHECK(uni_category('\n') == UNI_Cc); CHECK(uni_category(0x0301) == UNI_Mn);
    CHECK(uni_category(0x4E2D) == UNI_Lo); CHECK(uni_category(0x20AC) == UNI_Sc);
    CHECK(uni_category(0xD800) == UNI_Cs); CHECK(uni_category(0xE000) == UNI_Co);
    CHECK(uni_category(0x378) == UNI_Cn); CHECK(uni_category(0x110000) == UNI_Cn);
    CHECK(uni_category(0xFFFFFFFFu) == UNI_Cn);
    CHECK(uni_to_upper('a') == 'A'); CHECK(uni_to_lower('Z') == 'z');
    CHECK(uni_to_upper('1') == '1'); CHECK(uni_to_upper(0xE4) == 0xC4);
    CHECK(uni_to_lower(0x0416) == 0x0436); CHECK(uni_to_upper(0x03C9) == 0x03A9);
    CHECK(uni_to_upper(0xDF) == 0xDF);
    CHECK(uni_to_upper(0x10428) == 0x10400); CHECK(uni_to_upper(0x110000) == 0x110000);
}
static void t_es3(void) {
    int total, pass = es3_run_cases(1, &total, 0);
    t_total += total; t_pass += pass;
    pass = es3_run_cases(1, &total, 1);
    t_total += total; t_pass += pass;
    JS *J = js_new(); jv r; char b[128];
    J->ops_limit = 50000;
    CHECK(js_run(J, "try{for(;;){}}catch(e){}", 24, &r) == 1 && J->halted);
    J->ops_limit = 0;
    CHECK(js_run(J, "function f(){f()} try{f()}catch(e){e.name}", 42, &r) == 0 && js_to_cstr(J, r, b, sizeof b) && !strcmp(b, "RangeError"));
    CHECK(js_run(J, "x=", 2, &r) == 1);
    js_exc_text(J, b, sizeof b); CHECK(!strncmp(b, "SyntaxError", 11));
    char deep[3002]; memset(deep, '(', 1500); deep[1500] = '1'; memset(deep + 1501, ')', 1500);
    CHECK(js_run(J, deep, 3001, &r) == 1);
    CHECK(js_run(J, "var big=[]; for(var i=0;i<20000;i++) big.push({a:i,b:'x'+i}); big.length", 72, &r) == 0);
    size_t before = js_heap_bytes(J); js_gc(J); CHECK(js_heap_bytes(J) <= before);
    js_run(J, "big=null", 8, &r); js_gc(J); CHECK(js_heap_bytes(J) < before / 2);
    js_free(J);
}
static void t_tree_vectors(void) {
    static const struct { const char *in, *out; } v[] = {
#include "tree_vectors.inc"
    };
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
        dom_document d; dom_init(&d);
        int ok = html_parse_utf8(&d, v[i].in, (uint32_t)strlen(v[i].in));
        strbuf o; strbuf_init(&o, MEM_DOM);
        uint32_t el = 0; for (uint32_t c = dom_first_child(&d, dom_document_node(&d)); c; c = dom_next_sibling(&d, c)) if (dom_node_kind(&d, c) == DOM_ELEMENT) el = c;
        if (el) dom_serialize(&d, el, &o);
        CHECK(ok && !strcmp(strbuf_cstr(&o), v[i].out));
        strbuf_free(&o); dom_free(&d);
    }
}
static void csv(const char *l) { printf("mem,%s\n", l); }
void t_webview(void);
int main(void) {
    printf("# area,passed,total\n");
    area("core.arena", t_arena); area("core.pool", t_pool); area("core.vec", t_vec);
    area("core.map", t_map); area("core.atoms", t_atoms); area("core.bitset", t_bitset);
    area("core.strbuf", t_strbuf); area("core.slab", t_slab); area("net.url", t_url);
    area("core.unicode", t_unicode);
    area("parse.encoding", t_encoding);
    area("parse.html", t_html);
    area("parse.entities", t_entities_spec);
    area("dom.foundation", t_dom);
    area("html4.tree", t_html4_tree);
    area("net.http", t_http);
    area("net.cookie", t_cookie);
    area("web.storage", t_storage);
    area("js.es3", t_es3);
    area("parse.tree-vectors", t_tree_vectors);
    area("style.cascade", t_style_new);
    area("layout.chromium-golden", t_layout_new);
    area("codec.image", t_image_new);
    area("parse.charset", t_charset_new);
    area("dom.bindings", t_domjs_new);
    area("embed.webview", t_webview);
    area("embed.engine", t_engine);
    printf("# mem,subsystem,current,peak\n"); mem_report_csv(csv);
    printf("# total,%d,%d\n", t_pass, t_total);
    return g_fail;
}
