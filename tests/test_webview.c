#include "test.h"
#include "../include/parallax.h"
#include "../paint/font.h"
#include <stdlib.h>
#include <string.h>

static char g_msg[256], g_args[256], g_alert[64];
static int g_messages, g_navs;

static void on_message(void *u, plx_view *v, const char *json) { (void)u; (void)v; g_messages++; snprintf(g_msg, sizeof g_msg, "%s", json); }
static void on_alert(void *u, plx_view *v, const char *t) { (void)u; (void)v; snprintf(g_alert, sizeof g_alert, "%s", t); }
static int deny(void *u, plx_view *v, const char *url) { (void)u; (void)v; (void)url; g_navs++; return 0; }
static const char *add(void *u, plx_view *v, const char *args) { (void)v; snprintf(g_args, sizeof g_args, "%s", args); return (const char *)u; }

#define EVAL(v, src, want) do { char o_[256]; o_[0] = 0; plx_eval(v, src, o_, sizeof o_); if (strcmp(o_, want)) printf("webview:%d: '%s' -> '%s', expected '%s'\n", __LINE__, src, o_, want); CHECK(!strcmp(o_, want)); } while (0)

static int g_asked, g_asked_blocked;
static int refuse(void *user, plx_view *v, const char *url) { (void)user; (void)v; g_asked++; if (strstr(url, "ads.example")) g_asked_blocked = 1; return 0; }
static void spin(plx_view *v) { for (int i = 0; i < 5; i++) plx_update(v, 16); }

void t_webview(void) {
    plx_config c; memset(&c, 0, sizeof c); c.width = 200; c.height = 100; c.on_message = on_message; c.on_alert = on_alert;
    plx_view *v = plx_create(&c); CHECK(v != 0); if (!v) return;
    CHECK(plx_width(v) == 200 && plx_height(v) == 100);
    CHECK(plx_bind(v, "add", add, (void *)"{\"sum\":3}"));
    static const char html[] = "<title>T</title><body style='margin:0;background:#f00'><script>var got=[];parallax.onmessage=function(e){got.push(e.data.n)};"
        "parallax.postMessage({hello:1});var r=add(1,'a');addEventListener('parallaxmessage',function(e){got.push('ev'+e.detail.n)})</script>";
    CHECK(plx_load_html(v, html, sizeof html - 1, "about:app"));
    CHECK(plx_update(v, 16) == 1);
    CHECK(plx_pixels(v)[50 * 200 + 100] == 0xffff0000u);
    CHECK(g_messages == 1 && !strcmp(g_msg, "{\"hello\":1}"));
    CHECK(!strcmp(g_args, "[1,\"a\"]"));
    EVAL(v, "r.sum", "3");
    CHECK(!strcmp(plx_title(v), "T"));
    CHECK(plx_post_message(v, "{\"n\":7}"));
    EVAL(v, "got.join()", "7,ev7");
    CHECK(!plx_post_message(v, "not json"));
    CHECK(plx_bind(v, "later", add, (void *)"5"));
    EVAL(v, "later()+1", "6");
    EVAL(v, "window.marker=1", "1"); CHECK(plx_reload(v)); EVAL(v, "typeof window.marker+typeof later", "undefinedfunction");
    EVAL(v, "alert('hi');1", "1"); CHECK(!strcmp(g_alert, "hi"));
    CHECK(!plx_bind(v, "bad name", add, 0));
    static const char frame[] = "<iframe src=\"data:text/html,<script>var s='no';try{s=typeof parent.parallax.postMessage}catch(e){}parent.postMessage([typeof window.parallax,s],'*')</script>\"></iframe>"
        "<script>var seen='';onmessage=function(e){seen=''+e.data}</script>";
    CHECK(plx_load_html(v, frame, sizeof frame - 1, "about:app")); spin(v);
    EVAL(v, "seen", "undefined,no");
    CHECK(plx_load_url(v, "data:text/html,<p>x</p>")); spin(v);
    EVAL(v, "typeof window.parallax+typeof window.add", "undefinedundefined");
    CHECK(!plx_post_message(v, "1"));
    CHECK(plx_add_user_script(v, "window.early=document.getElementById('t')?'late':'early';GM_addStyle('#t{color:#0f0}');parallax.onmessage=function(e){window.got=e.data};parallax.postMessage(parallax.call('add',2))", 0, PLX_DOCUMENT_START));
    CHECK(plx_add_user_script(v, "// ==UserScript==\n// @match data:text/html,*\n// ==/UserScript==\nwindow.end=document.getElementById('t').textContent", 0, PLX_DOCUMENT_END));
    CHECK(plx_add_user_script(v, "window.wrong=1", "https://*.example.com/*", PLX_DOCUMENT_START));
    CHECK(plx_add_user_script(v, "this is not a script", 0, PLX_DOCUMENT_END));
    g_messages = 0; CHECK(plx_load_url(v, "data:text/html,<p id=t>x</p>")); spin(v);
    EVAL(v, "[window.early,window.end,window.wrong,typeof window.parallax,typeof window.add,getComputedStyle(document.getElementById('t')).color].join()", "early,x,,undefined,undefined,rgb(0, 255, 0)");
    CHECK(g_messages == 1 && !strcmp(g_msg, "{\"sum\":3}") && !strcmp(g_args, "[2]"));
    CHECK(plx_post_message(v, "9")); EVAL(v, "window.got", "9");
    static const char links[] = "<body style='margin:0'><a href='about:blank' style='display:block;width:100px;height:40px'>go</a><input id=i>";
    plx_destroy(v);
    c.allow_navigation = deny; v = plx_create(&c); CHECK(v != 0); if (!v) return;
    CHECK(plx_load_html(v, links, sizeof links - 1, "about:app")); spin(v);
    plx_pointer(v, PLX_POINTER_MOVE, 20, 20); CHECK(plx_over_link(v));
    plx_pointer(v, PLX_POINTER_DOWN, 20, 20); plx_pointer(v, PLX_POINTER_UP, 20, 20); spin(v);
    CHECK(g_navs == 1 && !strcmp(plx_url(v), "about:app"));
    EVAL(v, "document.getElementById('i').focus();1", "1"); CHECK(plx_editing(v));
    plx_text(v, "ab"); EVAL(v, "document.getElementById('i').value", "ab");
    CHECK(plx_resize(v, 300, 50) && plx_width(v) == 300);
    spin(v); EVAL(v, "innerWidth+'x'+innerHeight", "300x50");
    plx_destroy(v);
    c.allow_navigation = 0; c.keyboard = PLX_KEYBOARD_ON; c.width = 640; c.height = 480; v = plx_create(&c); CHECK(v != 0); if (!v) return;
    static const char field[] = "<body style='margin:0'><input id=i style='width:200px;height:30px'><p>x</p>";
    CHECK(plx_load_html(v, field, sizeof field - 1, "about:app")); spin(v);
    CHECK(!plx_keyboard_visible(v));
    plx_pointer(v, PLX_POINTER_DOWN, 20, 10); plx_pointer(v, PLX_POINTER_UP, 20, 10); spin(v);
    CHECK(plx_keyboard_visible(v)); EVAL(v, "innerHeight<480", "true");
    int top = 480 - (5 * 40 + 8) + 6, kw = (640 - 32) / 11, left = (640 - 11 * kw) / 2;
    plx_pointer(v, PLX_POINTER_DOWN, left + 5, top + 40 + 5); plx_pointer(v, PLX_POINTER_UP, left + 5, top + 40 + 5);
    plx_pointer(v, PLX_POINTER_DOWN, left + kw + 5, top + 40 + 5); spin(v);
    EVAL(v, "document.getElementById('i').value", "qw");
    plx_pointer(v, PLX_POINTER_DOWN, 640 - left - 10, top + 4 * 40 + 5); spin(v);
    CHECK(!plx_keyboard_visible(v)); EVAL(v, "innerHeight", "480");
    static const char fixed[] = "<body style='margin:0;height:2000px'><input id=i style='position:fixed;left:0;top:100px;width:200px;height:30px'><div id=d tabindex=0 style='position:absolute;top:1300px;width:100px;height:50px'>d</div>";
    CHECK(plx_load_html(v, fixed, sizeof fixed - 1, "about:app")); spin(v);
    plx_scroll(v, 300, 300, 0, 400); spin(v);
    plx_pointer(v, PLX_POINTER_DOWN, 20, 115); plx_pointer(v, PLX_POINTER_UP, 20, 115); spin(v);
    CHECK(plx_keyboard_visible(v));
    plx_eval(v, "document.getElementById('i').blur()", 0, 0); spin(v); CHECK(!plx_keyboard_visible(v));
    plx_eval(v, "document.getElementById('i').focus()", 0, 0);
    plx_pointer(v, PLX_POINTER_DOWN, 500, 20); plx_eval(v, "document.getElementById('i').focus()", 0, 0); plx_pointer(v, PLX_POINTER_UP, 500, 20); spin(v);
    CHECK(!plx_keyboard_visible(v));
    plx_destroy(v);
    c.allow_request = refuse; c.keyboard = PLX_KEYBOARD_OFF; v = plx_create(&c); CHECK(v != 0); if (!v) return;
    CHECK(plx_block(v, "*ads.example/*"));
    static const char net[] = "<script src='http://ads.example/a.js'></script><img src='http://other.example/b.png'><input id=i><script>var x=new XMLHttpRequest();x.open('GET','http://ads.example/c',false);x.send();var r=x.status</script>";
    g_asked = 0; CHECK(plx_load_html(v, net, sizeof net - 1, "http://app.example/")); spin(v);
    EVAL(v, "r", "0");
    CHECK(g_asked > 0 && !g_asked_blocked);
    plx_pointer(v, PLX_POINTER_DOWN, 20, 10); plx_pointer(v, PLX_POINTER_UP, 20, 10); spin(v);
    CHECK(!plx_keyboard_visible(v));
    static const char layers[] = "<body style='margin:0'><div style='position:fixed;inset:0'><div style='position:relative;z-index:1;height:100px;background:#00f'></div></div><div style='position:fixed;left:0;top:0;width:100px;height:40px;background:#f00' id=top></div>";
    CHECK(plx_load_html(v, layers, sizeof layers - 1, "about:app")); spin(v);
    CHECK((plx_pixels(v)[20 * 640 + 20] & 0xffffff) == 0xff0000);
    EVAL(v, "var r=document.getElementById('top').getBoundingClientRect();[r.x,r.y,document.elementFromPoint(20,20).id].join()", "0,0,top");
    static const char icons[] = "<style>@font-face{font-family:Ic;src:url(x.woff2) format('woff2'),url(data:font/ttf;base64,AAEAAAAHAAAAAAAAY21hcAAAAAAAAAB8AAAALGdseWYAAAAAAAAAqAAAACJoZWFkAAAAAAAAAMwAAAA2aGhlYQAAAAAAAAEEAAAAJGhtdHgAAAAAAAABKAAAAAhsb2NhAAAAAAAAATAAAAAGbWF4cAAAAAAAAAE4AAAABgAAAAEAAwABAAAADAAEACAAAAAEAAQAAQAA4AD//wAA4AD//yABAAEAAAAAAAEAAAAAA+gD6AADAAABAQEBAAAD6AAA/BgAAAAAA+gAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA+gAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA+gAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIB9AAAA+gAAAAAAAAAEQAAAABQAAACAAA=) format('truetype')}p{margin:0;font:100px/100px Ic}p::before{content:'\\e000'}</style><body style='margin:0'><p id=i></p><span style='font:100px Ic'>a</span>";
    CHECK(plx_load_html(v, icons, sizeof icons - 1, "about:app")); spin(v);
    CHECK((plx_pixels(v)[50 * 640 + 50] & 0xffffff) == 0x000000);
    CHECK((plx_pixels(v)[50 * 640 + 150] & 0xffffff) == 0xffffff);
    {
        static const uint8_t ttf[] = {0,1,0,0,0,7,0,0,0,0,0,0,99,109,97,112,0,0,0,0,0,0,0,124,0,0,0,44,103,108,121,102,0,0,0,0,0,0,0,168,0,0,0,34,104,101,97,100,0,0,0,0,0,0,0,204,0,0,0,54,104,104,101,97,0,0,0,0,0,0,1,4,0,0,0,36,104,109,116,120,0,0,0,0,0,0,1,40,0,0,0,8,108,111,99,97,0,0,0,0,0,0,1,48,0,0,0,6,109,97,120,112,0,0,0,0,0,0,1,56,0,0,0,6,0,0,0,1,0,3,0,1,0,0,0,12,0,4,0,32,0,0,0,4,0,4,0,1,0,0,224,0,255,255,0,0,224,0,255,255,32,1,0,1,0,0,0,0,0,1,0,0,0,0,3,232,3,232,0,3,0,0,1,1,1,1,0,0,3,232,0,0,252,24,0,0,0,0,3,232,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,3,232,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,3,232,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,1,244,0,0,3,232,0,0,0,0,0,0,0,17,0,0,0,0,80,0,0,2,0,0};
        uint8_t bad[sizeof ttf]; glyph_bmp g;
        for (unsigned k = 0; k < 4000; k++) {
            memcpy(bad, ttf, sizeof ttf);
            for (unsigned j = 0, x = k * 2654435761u; j < 1 + k % 6; j++, x = x * 1103515245u + 12345u) bad[(x >> 8) % sizeof ttf] = (uint8_t)x;
            char url[16]; snprintf(url, sizeof url, "u%u", k);
            int fam = font_web_family("Fz"); font_web_reset();
            if (font_web_add(fam, 400, url, bad, k % 3 ? (uint32_t)sizeof ttf : k % (uint32_t)sizeof ttf)) { int f = font_web_pick(fam, 400); if (f >= 0) { font_advance(f, 0xe000); font_render(f, 0xe000, 40, 0, 0, &g); font_has(f, 'a'); } }
        }
    }
    static const char sized[] = "<style>body{margin:0}div{width:50vw;height:10vh;background:#000}video{width:100%;height:50px;background:#f00;display:block}</style><div id=d></div><video id=m></video><script>var seen=[];window.onresize=function(){seen.push(innerWidth+'x'+document.getElementById('d').offsetWidth)};</script>";
    CHECK(plx_load_html(v, sized, sizeof sized - 1, "about:app")); spin(v);
    CHECK(plx_resize(v, 400, 300)); spin(v);
    EVAL(v, "[seen.join(),document.getElementById('m').offsetWidth,document.getElementById('d').offsetHeight].join(' ')", "400x200 400 30");
    CHECK(plx_resize(v, 640, 480)); spin(v);
    EVAL(v, "seen.join()", "400x200,640x320");
    int16_t pcm[64]; CHECK(plx_audio(v, pcm, 32) == 0);
    uint32_t two[2] = { 0xff000000u, 0xffffffffu }, y = 0; plx_to_yuyv(two, 2, 1, &y); CHECK((y >> 24) == 16 && ((y >> 8) & 255) == 235);
    const plx_api *api = plx_get_api(); CHECK(api && api->version == PLX_API_VERSION && api->create == plx_create && api->post_message == plx_post_message);
    plx_destroy(v); font_shutdown();
}
