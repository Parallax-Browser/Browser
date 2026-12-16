#ifndef PARALLAX_DEMO_H
#define PARALLAX_DEMO_H
#include "site.h"

static const char DEMO_PAGE[] =
    "<!DOCTYPE html><meta charset=utf-8><title>Parallax WebView</title>"
    "<style>body{font-family:sans-serif;margin:0;padding:24px;background:#f6f6f8;color:#1d1d22}h1{color:#3565d8;margin:0 0 8px}"
    "button{font-size:18px;padding:10px 18px;margin:0 8px 0 0;border:0;border-radius:8px;background:#3565d8;color:#fff}"
    "input{font-size:18px;padding:8px;width:260px}p{margin:14px 0}#o{min-height:24px}</style>"
    "<h1>Parallax WebView</h1><p>This page runs inside a C program.</p>"
    "<p>Seconds counted by the program: <b id=s>0</b></p><p><input id=n value=friend></p>"
    "<p><button id=g>Call C</button><button id=m>Send message</button><button id=q>Quit</button></p><p id=o></p>"
    "<script>function el(i){return document.getElementById(i)}var clicks=0;"
    "parallax.onmessage=function(e){var d=e.data;if(d.seconds!==undefined)el('s').textContent=d.seconds;"
    "if(d.echo)el('o').textContent='The program received '+JSON.stringify(d.echo)};"
    "el('g').onclick=function(){el('o').textContent=greet(el('n').value)};"
    "el('m').onclick=function(){parallax.postMessage({clicks:++clicks})};"
    "el('q').onclick=function(){parallax.postMessage({quit:true})}</script>";

typedef struct { const plx_api *px; const char *host; int quit, seconds; double pending; site web; } demo;

static const char *demo_greet(void *user, plx_view *view, const char *args) {
    static char reply[512]; demo *d = user; (void)view;
    const char *from = strchr(args, '"'), *to = args + strlen(args);
    while (to > args && *to != '"') to--;
    int n = from && to > from ? (int)(to - from - 1) : 0; if (n > 200) n = 0;
    snprintf(reply, sizeof reply, "\"Hello %.*s, this is C on %s.\"", n, from ? from + 1 : "", d->host);
    return reply;
}
static void demo_message(void *user, plx_view *view, const char *json) {
    demo *d = user; char back[600];
    printf("message from the page: %s\n", json); fflush(stdout);
    if (strstr(json, "\"quit\"")) { d->quit = 1; return; }
    if (strlen(json) < sizeof back - 16) { snprintf(back, sizeof back, "{\"echo\":%s}", json); d->px->post_message(view, back); }
}
static plx_view *demo_open(demo *d, int width, int height) {
    plx_config c; memset(&c, 0, sizeof c); c.width = width; c.height = height; c.user = d; c.on_message = demo_message;
    site_config(&d->web, &c);
    plx_view *view = d->px->create(&c); if (!view) return 0;
    d->px->bind(view, "greet", demo_greet, d);
    site_apply(&d->web, d->px, view);
    if (d->web.url[0]) d->px->load_url(view, d->web.url);
    else d->px->load_html(view, DEMO_PAGE, sizeof DEMO_PAGE - 1, "about:demo");
    return view;
}
static void demo_step(demo *d, plx_view *view, double elapsed_ms) {
    d->pending += elapsed_ms;
    if (d->pending >= 1000) {
        d->pending -= 1000; if (d->pending > 1000) d->pending = 0;
        char json[48]; snprintf(json, sizeof json, "{\"seconds\":%d}", ++d->seconds);
        if (!d->web.url[0]) d->px->post_message(view, json);
    }
}
#endif
