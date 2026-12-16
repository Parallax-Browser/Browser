#define _POSIX_C_SOURCE 200809L
#include "../media/mse.h"
#include <strings.h>
#include "test.h"
#include <unistd.h>
#include <sys/stat.h>
#include "../embed/page.h"
#include "../media/media.h"
#include "../embed/engine.h"
#include "../web/jsdom.h"
#include "../core/mem.h"
#include "../paint/font.h"
#include "../paint/render.h"
#include "../parse/charset.h"
#include "../net/cookie.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void domjs_stress(page *p);
static int g_stress;
static char alerts[2048];
static void on_alert(void *u, const char *m) { (void)u; size_t l = strlen(alerts); snprintf(alerts + l, sizeof alerts - l, "%s|", m); }
static int on_confirm(void *u, const char *m) { (void)u; return !strcmp(m, "yes?"); }
static int on_prompt(void *u, const char *m, const char *d, char *out, int cap) { (void)u; (void)m; snprintf(out, (size_t)cap, "%s!", d); return 1; }

static page *open_page(const char *html, const char *url) {
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; o.js = 1; o.js_ops_limit = 2000000; o.on_alert = on_alert; o.on_confirm = on_confirm; o.on_prompt = on_prompt;
    alerts[0] = 0; page *p = page_open(&o); if (!p) return 0;
    if (!page_set_html(p, url ? url : "http://example.test/dir/page.html?q=1#frag", html, (uint32_t)strlen(html))) { page_close(p); return 0; }
    return p;
}
static int ev(page *p, const char *src, const char *expect, int line) {
    char out[1024]; if (g_stress) { domjs_stress(p); } int ok = page_eval(p, src, out, sizeof out);
    if (!ok || strcmp(out, expect)) { fprintf(stderr, "domjs %s:%d: '%s' -> '%s' (ok=%d), expected '%s'\n", g_stress ? "stress" : "normal", line, src, out, ok, expect); return 0; }
    return 1;
}
#define EV(src, exp) CHECK(ev(p, src, exp, __LINE__))

static const char *DOC =
"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\" \"http://www.w3.org/TR/html4/strict.dtd\"><html><head><title>Titel</title>"
"<style>#box{width:100px;height:20px;color:red;margin-left:5px}</style></head><body>"
"<div id=box class=\"a b\" title=t><p>Hello <b>World</b></p><p>two</p></div>"
"<form name=f id=f action=\"go.cgi\" method=get><input type=text name=q value=\"a b\"><input type=checkbox name=c><input type=radio name=r value=1 checked><input type=radio name=r value=2>"
"<select name=s><option value=x>X</option><option>Y y</option></select><textarea name=ta>line</textarea><input type=hidden name=h value=\"&amp;\"><input type=submit name=go value=Go><input type=reset value=R></form>"
"<table id=tb><thead><tr><th>h</th></tr></thead><tbody><tr><td>1</td><td>2</td></tr></tbody></table>"
"<a href=\"next.html\" name=top>link</a><img src=\"data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACwAAAAAAQABAAACAkQBADs=\" name=pic></body></html>";

static void t_tree(void) {
    page *p = open_page(DOC, 0); CHECK(p != 0); if (!p) return;
    EV("document.title", "Titel"); EV("document.documentElement.tagName", "HTML"); EV("document.body.nodeName", "BODY");
    EV("var b=document.getElementById('box'); b.tagName+' '+b.className+' '+b.title+' '+b.id", "DIV a b t box");
    EV("b.childNodes.length+' '+b.firstChild.nodeName+' '+b.lastChild.firstChild.nodeValue", "2 P two");
    EV("b.firstChild.innerHTML", "Hello <b>World</b>"); EV("b.firstChild.textContent", "Hello World");
    EV("b.parentNode===document.body", "true"); EV("b.firstChild.nextSibling.previousSibling===b.firstChild", "true");
    EV("document.getElementsByTagName('p').length", "2"); EV("document.getElementsByTagName('p')[1].innerHTML", "two"); EV("b.getElementsByTagName('*').length", "3");
    EV("var n=document.createElement('p'); n.appendChild(document.createTextNode('three')); b.appendChild(n); document.getElementsByTagName('p').length", "3");
    EV("b.removeChild(n); b.childNodes.length", "2"); EV("b.insertBefore(n, b.firstChild); b.firstChild.innerHTML", "three");
    EV("var c=b.cloneNode(true); c.id='copy'; document.body.appendChild(c); document.getElementById('copy').childNodes.length", "3");
    EV("b.innerHTML='<i>new</i><span>s</span>'; b.childNodes.length+' '+b.firstChild.tagName", "2 I");
    EV("b.setAttribute('data','v'); b.getAttribute('data')+' '+b.getAttribute('nix')+' '+b.hasAttribute('data')", "v null true");
    EV("b.removeAttribute('data'); b.hasAttribute('data')", "false"); EV("b.attributes.length>=2", "true");
    EV("try{b.appendChild(document.body)}catch(e){e.message}", "HIERARCHY_REQUEST_ERR");
    EV("try{document.body.removeChild(b.firstChild)}catch(e){e.message}", "NOT_FOUND_ERR");
    EV("document.forms.length+' '+document.images.length+' '+document.links.length+' '+document.anchors.length", "1 1 1 1");
    EV("document.all.box.id+' '+document.f.name+' '+document.pic.name", "box f pic"); EV("document.nodeType+' '+b.nodeType+' '+b.firstChild.firstChild.nodeType", "9 1 3");
    EV("document.compatMode", "CSS1Compat"); EV("document.bgColor='#123456'; document.body.getAttribute('bgcolor')+document.bgColor", "#123456#123456"); EV("document.title='T2'; document.title", "T2"); EV("document.URL", "http://example.test/dir/page.html?q=1#frag"); EV("document.domain", "example.test");
    EV("document.links[0].href", "http://example.test/dir/next.html"); EV("String(document.getElementById('nix'))", "null");
    EV("var t=document.getElementById('tb'); t.rows.length+' '+t.rows[1].cells.length+' '+t.rows[1].cells[1].innerHTML+' '+t.rows[1].rowIndex+' '+t.tBodies.length", "2 2 2 1 1");
    EV("var r=t.insertRow(-1); r.insertCell(0).innerHTML='z'; t.rows.length+' '+t.rows[2].cells[0].innerHTML", "3 z");
    EV("t.deleteRow(2); t.rows.length", "2");
    page_close(p);
}
static void t_style(void) {
    page *p = open_page(DOC, 0); CHECK(p != 0); if (!p) return;
    EV("var b=document.getElementById('box'); b.offsetWidth+' '+b.offsetHeight+' '+b.offsetLeft", "100 20 13");
    EV("b.style.width", ""); EV("b.style.width='150px'; b.style.width+' '+b.offsetWidth", "150px 150");
    EV("b.style.backgroundColor='blue'; b.style.cssText", "width: 150px; background-color: blue;");
    EV("b.getAttribute('style')", "width: 150px; background-color: blue;");
    EV("b.style.width=''; b.style.cssText", "background-color: blue;");
    EV("getComputedStyle(b,null).color", "rgb(255, 0, 0)"); EV("window.getComputedStyle(b,null).getPropertyValue('margin-left')", "5px");
    EV("b.currentStyle.backgroundColor", "rgb(0, 0, 255)"); EV("getComputedStyle(b,null).display", "block");
    EV("b.style.display='none'; b.offsetWidth", "0");
    EV("b.style.display=''; b.className='x'; document.getElementById('box').offsetHeight", "20");
    EV("window.innerWidth+' '+screen.width", "800 800");
    page_close(p);
}
static void t_forms(void) {
    page *p = open_page(DOC, 0); CHECK(p != 0); if (!p) return;
    EV("var f=document.forms['f']; f.elements.length+' '+f.length+' '+f.q.value+' '+f.q.type", "9 9 a b text");
    EV("f.r.length+' '+f.r[0].checked+' '+f.r[1].checked", "2 true false"); EV("f.r[1].checked=true; f.r[0].checked+' '+f.r[1].checked", "false true");
    EV("f.s.value+' '+f.s.selectedIndex+' '+f.s.options.length+' '+f.s.type", "x 0 2 select-one");
    EV("f.s.selectedIndex=1; f.s.value+'/'+f.s.options[1].text", "Y y/Y y");
    EV("f.s.options[f.s.options.length]=new Option('Zed','z'); f.s.options.length+' '+f.s.options[2].value", "3 z");
    EV("f.s.options[2]=null; f.s.options.length", "2");
    EV("f.ta.value", "line"); EV("f.ta.value='new\\ntwo'; f.ta.value", "new\ntwo"); EV("f.q.value='x=y&z'; f.q.value", "x=y&z"); EV("f.c.checked", "false");
    EV("f.c.click(); f.c.checked", "true"); EV("f.c.onclick=function(){return false}; f.c.click(); f.c.checked", "true"); EV("f.c.onclick=null; f.c.click(); f.c.checked", "false");
    EV("var n=0; f.c.onchange=function(){n++}; f.c.click(); n", "1");
    EV("f.reset(); f.q.value+'|'+f.c.checked+'|'+f.r[0].checked+'|'+f.ta.value+'|'+f.s.selectedIndex", "a b|false|true|line|0");
    EV("f.onsubmit=function(){return false}; f.go.click(); 1", "1"); CHECK(page_pending_url(p, 0) == 0);
    EV("f.onsubmit=null; f.q.value='1 \\u00e4'; f.go.click(); 1", "1");
    const char *u = page_pending_url(p, 0); CHECK(u && !strcmp(u, "http://example.test/dir/go.cgi?q=1+%C3%A4&r=1&s=x&ta=line&h=%26&go=Go"));
    if (u && strcmp(u, "http://example.test/dir/go.cgi?q=1+%C3%A4&r=1&s=x&ta=line&h=%26&go=Go")) fprintf(stderr, "url=%s\n", u);
    page_close(p);
    p = open_page("<form action=/p method=post><input name=a value=1></form>", 0); CHECK(p != 0); if (!p) return;
    EV("document.forms[0].submit(); 1", "1"); const char *body = 0; u = page_pending_url(p, &body); CHECK(u && !strcmp(u, "http://example.test/p")); CHECK(body && !strcmp(body, "a=1"));
    page_close(p);
}
static void t_events(void) {
    page *p = open_page("<body onload=\"window.log+='load;'\"><script>var log='';</script><div id=o onclick=\"log+='attr-outer;'\"><button id=b onclick=\"log+='attr('+event.type+');'\">x</button></div><a id=a href=\"z.html\">z</a></body>", 0);
    CHECK(p != 0); if (!p) return;
    EV("log", "load;");
    EV("log=''; var b=document.getElementById('b'), o=document.getElementById('o'); b.click(); log", "attr(click);attr-outer;");
    EV("log=''; b.addEventListener('click',function(e){log+='bubble-b '+e.eventPhase+';'},false); o.addEventListener('click',function(e){log+='cap-o;'},true); document.addEventListener('click',function(e){log+='doc:'+e.target.id+';'},false); b.click(); log",
       "cap-o;attr(click);bubble-b 2;attr-outer;doc:b;");
    EV("log=''; function h(e){log+='once;'; e.stopPropagation()} b.addEventListener('click',h,false); b.click(); log", "cap-o;attr(click);bubble-b 2;once;");
    EV("b.removeEventListener('click',h,false); log=''; b.attachEvent('onclick',function(){log+='ie:'+window.event.type+':'+window.event.srcElement.id+';'; window.event.cancelBubble=true}); b.click(); log", "cap-o;attr(click);bubble-b 2;ie:click:b;");
    EV("b.setAttribute('onclick',\"log+='new;'\"); log=''; b.click(); log.indexOf('new;')>=0", "true");
    EV("var e=document.createEvent('Events'); e.initEvent('boom',true,true); var got=''; o.addEventListener('boom',function(x){got=x.type; x.preventDefault()},false); var r=b.dispatchEvent(e); got+' '+r", "boom false");
    EV("var a=document.getElementById('a'); a.onclick=function(){return false}; a.click(); 1", "1"); CHECK(page_pending_url(p, 0) == 0);
    EV("a.onclick=null; a.click(); 1", "1"); const char *u = page_pending_url(p, 0); CHECK(u && !strcmp(u, "http://example.test/dir/z.html"));
    EV("var k=''; document.onkeydown=function(e){k+=e.keyCode}; 1", "1");
    page_close(p);
    p = open_page("<body style=\"margin:0\"><div style=\"width:50px;height:50px\" onclick=\"alert('A')\">a</div><div style=\"width:50px;height:50px\" onclick=\"alert('B')\">b</div></body>", 0); CHECK(p != 0); if (!p) return;
    page_click(p, 10, 70); page_click(p, 10, 10); page_click(p, 300, 300); CHECK(!strcmp(alerts, "B|A|")); page_close(p);
}
static void t_maps(void) {
    page *p = open_page("<body style=\"margin:0\"><img src=\"data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACwAAAAAAQABAAACAkQBADs=\" width=200 height=100 usemap=\"#m\" border=0>"
        "<map name=m><area shape=rect coords=\"0,0,50,50\" href=r.html><area shape=circle coords=\"100,50,20\" href=c.html><area shape=poly coords=\"150,0,200,0,200,50\" href=p.html><area shape=rect coords=\"0%,60%,50%,100%\" href=pc.html></map></body>", 0);
    CHECK(p != 0); if (!p) return;
    static const struct { int x, y; const char *u; } t[] = { { 10, 10, "r.html" }, { 100, 65, "c.html" }, { 190, 10, "p.html" }, { 30, 90, "pc.html" }, { 70, 10, 0 }, { 155, 40, 0 } };
    for (int i = 0; i < 6; i++) {
        page_click(p, t[i].x, t[i].y); const char *u = page_pending_url(p, 0); char want[128]; snprintf(want, sizeof want, "http://example.test/dir/%s", t[i].u ? t[i].u : "");
        CHECK(t[i].u ? u && !strcmp(u, want) : !u); if (u) page_eval(p, "1", 0, 0);
        page_close(p); p = open_page("<body style=\"margin:0\"><img src=\"data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACwAAAAAAQABAAACAkQBADs=\" width=200 height=100 usemap=\"#m\" border=0>"
            "<map name=m><area shape=rect coords=\"0,0,50,50\" href=r.html><area shape=circle coords=\"100,50,20\" href=c.html><area shape=poly coords=\"150,0,200,0,200,50\" href=p.html><area shape=rect coords=\"0%,60%,50%,100%\" href=pc.html></map></body>", 0); if (!p) return;
    }
    page_close(p);
}
static uint32_t g_fb[200 * 100]; static int g_presents; static char g_title[64];
static void present(void *u, int x, int y, int w, int h, const void *px, int stride, engine_pixfmt f) { (void)u; (void)x; (void)y; (void)f; g_presents++; if (w == 200 && h == 100 && stride == 800) memcpy(g_fb, px, sizeof g_fb); }
static void on_title(void *u, const char *t) { (void)u; snprintf(g_title, sizeof g_title, "%s", t); }
static void key(page *p, int code, int ch) { page_key(p, code, ch, 0, 1); page_key(p, code, ch, 0, 0); }
static void t_input(void) {
    page *p = open_page("<style>body{margin:0}a:hover{color:red}</style><form action=s><input name=a style=\"width:100px\" onchange=\"log+='chg;'\" onfocus=\"log+='foc;'\" onblur=\"log+='blur;'\"><br><textarea name=t></textarea><select name=s><option>1<option>2</select><input type=checkbox name=c><input type=submit value=ok></form>"
        "<script>var log='', keys=''; document.onkeydown=function(e){keys+=e.keyCode+',';}</script><p><a href=#x onmouseover=\"log+='over;'\" onmouseout=\"log+='out;'\">link</a></p><div style=height:2000px></div><p id=x>ziel</p>", 0);
    CHECK(p != 0); if (!p) return;
    page_click(p, 10, 10); EV("log+document.activeElement.name", "foc;a");
    key(p, 72, 'h'); key(p, 73, 'i'); key(p, 0, 0xe4); key(p, 8, 0); EV("document.forms[0].a.value", "hi"); EV("keys", "72,73,0,8,");
    EV("log=''; 1", "1"); key(p, 9, 0); EV("log+'|'+document.activeElement.name", "chg;blur;|t");
    key(p, 65, 'a'); key(p, 13, 0); key(p, 66, 'b'); EV("document.forms[0].t.value", "a\nb");
    key(p, 9, 0); key(p, 40, 0); EV("document.forms[0].s.value", "2"); key(p, 9, 0); key(p, 32, ' '); EV("document.forms[0].c.checked", "true");
    EV("log=''; var a=document.links[0]; var ay=a.offsetTop; 1", "1"); char out[32]; page_eval(p, "ay", out, sizeof out); int ay = atoi(out);
    page_pointer(p, 0, 5, ay + 5); EV("getComputedStyle(document.links[0],null).color", "rgb(255, 0, 0)"); page_pointer(p, 0, 150, ay + 5); EV("log", "over;out;"); EV("getComputedStyle(document.links[0],null).color!='rgb(255, 0, 0)'", "true");
    page_click(p, 5, ay + 5); CHECK(page_follow(p) == 0); int sx, sy; page_scroll(p, &sx, &sy); CHECK(sy > 500);
    page_set_scroll(p, 0, 0); page_click(p, 10, 10); key(p, 13, 0); const char *u = page_pending_url(p, 0); CHECK(u && strstr(u, "/dir/s?a=hi&t=a%0D%0Ab&s=2&c=on"));
    page_close(p);
    engine_config c; memset(&c, 0, sizeof c); c.abi_version = ENGINE_ABI_VERSION; c.width = 200; c.height = 100; c.pixfmt = PIX_XRGB8888; c.js_enabled = 1; c.images_enabled = 1;
    engine *e = engine_create(&c); CHECK(e != 0); if (!e) return; engine_host h; memset(&h, 0, sizeof h); h.present = present; h.title_changed = on_title; engine_set_host(e, &h);
    CHECK(engine_load_url(e, "data:text/html,<title>E</title><body style='margin:0' bgcolor='%23ff0000'><div style='height:50px' onclick=\"document.bgColor='%2300ff00';document.title='K'\">x</div><div style='height:500px;background:blue'></div>"));
    g_presents = 0; CHECK(engine_tick(e) == 1); CHECK(g_presents == 1 && (g_fb[10 * 200 + 100] & 0xffffff) == 0xff0000 && !strcmp(g_title, "E")); CHECK(engine_tick(e) == 0 && g_presents == 1);
    engine_input_pointer(e, ENGINE_POINTER_DOWN, 100, 10); engine_input_pointer(e, ENGINE_POINTER_UP, 100, 10); CHECK(engine_tick(e) == 1); CHECK(!strcmp(g_title, "K") && !strcmp(engine_title(e), "K"));
    engine_input_scroll(e, 0, 200); CHECK(engine_tick(e) == 1); CHECK((g_fb[10 * 200 + 100] & 0xffffff) == 0x0000ff);
    engine_destroy(e);
}
static void t_controls_and_wrapping(void) {
    page *p = open_page("<!DOCTYPE html><style>body{margin:0} div{width:100px;font:16px monospace} .s{display:inline-block;width:auto;max-width:40px}</style><body>"
        "<progress id=pr value=0.5></progress><meter id=me value=3 max=10></meter><input id=ra type=range min=0 max=10 value=2><input id=co type=color value='#ff0000'>"
        "<div id=a>abcdefghijklmnopqrstuvwxyz</div><div id=b style='overflow-wrap:break-word'>abcdefghijklmnopqrstuvwxyz</div>"
        "<div id=c style='word-break:break-all'>ab cdefghijklmnopqrstuvwxyz</div><div class=s id=d style='overflow-wrap:anywhere'>abcdefghijklm</div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("['pr','me','ra','co'].map(function(i){var r=document.getElementById(i).getBoundingClientRect(); return r.width>20&&r.height>8}).join()", "true,true,true,true");
    EV("function h(i){return document.getElementById(i).getBoundingClientRect().height} [h('a')<30, h('b')>40, h('c')>40, h('d')>40].join()", "true,true,true,true");
    EV("document.getElementById('d').getBoundingClientRect().width<=40", "true");
    EV("getComputedStyle(document.getElementById('b')).display", "block");
    EV("var e=document.getElementById('a'); [e.onclick, e.onYtAction_, e.online, e.onwards].join('|')+' '+[e.onclick===null, e.onYtAction_===undefined]", "||| true,true");
    EV("Object.getPrototypeOf(e).onThing=function(){return 7}; e.onThing()", "7");
    EV("var n=0; e.onclick=function(){n++}; e.click(); e.online='yes'; [n, e.online]+''", "1,yes");
    EV("var base={k:1}, o={}; o.__proto__=base; [o.k, o.__proto__===base, Object.keys(o).length]+''", "1,true,0");
    EV("['setAttribute','innerHTML','children'].map(function(n){return Element.prototype.hasOwnProperty(n)}).concat(Node.prototype.hasOwnProperty('parentNode'))+''", "true,true,true,true");
    EV("var t=document.createTextNode('x'); [t instanceof Text, t instanceof CharacterData, Object.getPrototypeOf(t)===Text.prototype, t.isConnected, document.body.isConnected]+''", "true,true,true,false,true");
    EV("Object.getOwnPropertyDescriptor(Node.prototype,'parentNode').get.call(e)===document.body", "true");
    EV("var at=e.attributes; [at.getNamedItem('ID').value, at.item(0).name, at instanceof NamedNodeMap]+''", "a,id,true");
    page_close(p); font_shutdown();
}

static void t_end_states(void) {
    page *p = open_page("<!DOCTYPE html><style>body{margin:0} div{height:20px;width:100px}"
        "@keyframes show{from{opacity:0}50%{opacity:.5}to{opacity:1;width:50px}} @-webkit-keyframes hide{100%{visibility:hidden}}"
        "#a{opacity:0;animation:show .3s ease forwards} #b{animation:2s 1s linear hide both} #c{opacity:0;animation-name:show;animation-fill-mode:forwards}"
        "#d{opacity:0;animation:show 1s} #e{animation:show 1s infinite forwards} #f{animation:nothing 1s forwards, show 1s forwards}"
        "#g{width:80px !important;animation:show 1s forwards} #o{position:absolute;left:0;top:0;width:200px;height:200px;pointer-events:none}</style><body>"
        "<div id=a>a</div><div id=b>b</div><div id=c>c</div><div id=d>d</div><div id=e>e</div><div id=f>f</div><div id=g>g</div><div id=o></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function s(i){return getComputedStyle(document.getElementById(i))} [s('a').opacity, s('b').visibility, s('c').opacity, s('d').opacity, s('e').width, s('f').width, s('g').width].join()", "1,hidden,1,0,100px,50px,80px");
    EV("document.elementFromPoint(5,5).id+' '+document.elementsFromPoint(5,5).length", "a 3");
    page_close(p); font_shutdown();
}

static void t_sticky(void) {
    page *p = open_page("<!DOCTYPE html><style>body{margin:0}#h{position:sticky;top:0;height:20px}#s{height:200px}#t{position:sticky;top:20px;height:10px}</style>"
        "<div id=h></div><div id=s><div id=t></div></div><div id=end style=height:2000px></div><script>"
        "function y(e){return e.getBoundingClientRect().top}</script>", 0);
    CHECK(p != 0); if (!p) return;
    EV("[y(h),y(t),y(end),getComputedStyle(h).position]+''", "0,20,220,sticky");
    EV("scrollTo(0,100);[y(h),y(t),y(end),document.elementFromPoint(1,25).id]+''", "0,20,120,t");
    EV("scrollTo(0,215);[y(h),y(t)]+''", "0,-5");
    EV("scrollTo(0,0);end.scrollIntoView();[scrollY,y(end)]+''", "220,0");
    EV("end.scrollIntoView({block:'end'});y(end)+end.offsetHeight==innerHeight", "true");
    page_close(p); font_shutdown();
}
static void t_observers(void) {
    page *p = open_page("<!DOCTYPE html><style>body{margin:0}#a{height:50px}#pad{height:1500px}#b{height:50px}#box{width:100px;height:40px;padding:5px}</style>"
        "<div id=a></div><div id=box></div><div id=pad></div><div id=b></div><div id=n style=display:none></div><script>var log='',res=[],n_scroll=0;"
        "addEventListener('scroll',function(){n_scroll++});var io=new IntersectionObserver(function(es){es.forEach(function(e){log+=e.target.id+(e.isIntersecting?'+':'-')})});"
        "io.observe(a);io.observe(b);io.observe(n);new ResizeObserver(function(es){var r=es[0].contentRect;res.push(r.width+'x'+r.height)}).observe(box);</script>", 0);
    CHECK(p != 0); if (!p) return;
    page_tick(p, 1);
    EV("log+' '+res", "a+b-n- 100x40");
    EV("log='';scrollTo({top:1e6,behavior:'smooth'});scrollY+innerHeight==document.documentElement.scrollHeight", "true");
    page_tick(p, 1); EV("log+' '+n_scroll", "a-b+ 1");
    EV("log='';box.style.width='200px';1", "1"); page_tick(p, 1); EV("res+' '+log", "100x40,200x40 ");
    EV("scrollTo(0,0);scrollBy({top:30});scrollY", "30");
    EV("var r=document.documentElement;[r.clientHeight==innerHeight,r.scrollHeight>1600,r.scrollTop]+''", "true,true,30");
    EV("r.scrollTop=40;[scrollY,r.offsetHeight==r.scrollHeight]+''", "40,true");
    page_close(p); font_shutdown();
}
static void t_decoration(void) {
    page *p = open_page("<!DOCTYPE html><style>#a{text-decoration:underline dotted red 2px;outline:1px solid;outline-offset:3px}a{text-decoration-color:#00f;text-decoration-style:wavy}</style>"
        "<span id=a>x</span><a id=b href=#>y</a><script>function cs(e,n){return getComputedStyle(e).getPropertyValue(n)}</script>", 0);
    CHECK(p != 0); if (!p) return;
    EV("[cs(a,'text-decoration-line'),cs(a,'text-decoration-style'),cs(a,'text-decoration-color'),cs(a,'outline-offset')].join()", "underline,dotted,rgb(255, 0, 0),3px");
    EV("[cs(b,'text-decoration-line'),cs(b,'text-decoration-style'),cs(b,'text-decoration-color')].join()", "underline,wavy,rgb(0, 0, 255)");
    EV("[CSS.supports('object-position','left 2px'),CSS.supports('text-underline-offset','3px'),CSS.supports('text-decoration','none')].join()", "true,true,true");
    page_close(p); font_shutdown();
}
static void t_events_api(void) {
    page *p = open_page("<!DOCTYPE html><body style=margin:0><input id=i><x-f></x-f><dialog id=dl></dialog><script>var k='',c='';"
        "i.addEventListener('keydown',function(e){k+=[e.key,e.code,e.keyCode,e instanceof KeyboardEvent].join()+';'});"
        "i.addEventListener('click',function(e){c=[e instanceof MouseEvent,e instanceof PointerEvent,e.button,e.detail,e.movementX,typeof e.getModifierState].join()});</script>", 0);
    CHECK(p != 0); if (!p) return;
    page_click(p, 5, 5); EV("c", "true,true,0,1,0,function");
    page_key(p, 65, 'a', 0, 1); key(p, 13, 0); key(p, 37, 0);
    EV("k", "a,KeyA,65,true;Enter,Enter,13,true;ArrowLeft,ArrowLeft,37,true;");
    EV("var m=new MouseEvent('x',{clientX:5});[m instanceof MouseEvent,m instanceof Event,m.button,m.clientX,m.pageY,new KeyboardEvent('keydown').key===''].join()", "true,true,0,5,0,true");
    EV("class E extends CustomEvent{};var e=new E('y',{detail:2});[e instanceof E,e.detail,document.createEvent('MouseEvents') instanceof MouseEvent].join()", "true,2,true");
    EV("var n=0;customElements.define('x-f',class extends HTMLElement{constructor(){super();var t=this.attachInternals();t.setValidity({valueMissing:true},'m');n=t.validity.valid?0:1}});customElements.upgrade(document.querySelector('x-f'));n", "1");
    EV("[dl.returnValue,(dl.showModal(),dl.close('ok'),dl.returnValue),i.returnValue,'onhashchange' in window,window.onhashchange].join()", ",ok,,true,");
    EV("document.body.childElementCount>2", "true");
    page_close(p); font_shutdown();
}
static void t_late_builtins(void) {
    page *p = open_page("<!DOCTYPE html><body>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var u=new Uint8Array([3,1,255]);[u.toSorted().join(),u.toReversed().join(),u.with(-1,7).join(),u.join()].join(' ')", "1,3,255 255,1,3 3,1,7 3,1,255");
    EV("[u.toBase64(),u.toHex(),Uint8Array.fromBase64('AwH/').join(),Uint8Array.fromHex('0301ff').join()].join(' ')", "AwH/ 0301ff 3,1,255 3,1,255");
    EV("var r;try{Uint8Array.fromHex('0g')}catch(e){r=e.name}[r,new Uint8Array(u.buffer.transfer(5)).join(),typeof Symbol.dispose].join(' ')", "SyntaxError 3,1,255,0,0 symbol");
    page_close(p); font_shutdown();
}
static void t_url(void) {
    page *p = open_page("<!DOCTYPE html><body><a id=a href='HTTP://Ex%41mple.COM:080/x/../y?q#h'></a><input id=i minlength=-5>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var a=document.getElementById('a');[a.href,a.hostname,a.port].join(' ')", "http://example.com/y?q#h example.com ");
    EV("var u=new URL('//[1:0::0:1]:99999'.slice(0,-6),'https://a/');[u.host,u.origin].join(' ')", "[1::1] https://[1::1]");
    EV("[new URL('http://0x7f.1/').host,new URL('http://faß.de/').host,URL.canParse('http://a b/'),URL.canParse('x')].join(' ')", "127.0.0.1 xn--fa-hia.de false false");
    EV("var v=new URL('http://u:p@h:81/a b?c d#e f');v.port='80';v.protocol='https';v.pathname='z';v.searchParams.append('k','1 2');v.href", "https://u:p@h/z?c+d=&k=1+2#e%20f");
    EV("var i=document.getElementById('i');i.maxLength=5;[i.minLength,i.maxLength,i.type,i.dir===''].join(' ')", "-1 5 text true");
    page_close(p); font_shutdown();
}
static void t_listeners(void) {
    page *p = open_page("<!DOCTYPE html><body><div id=a><b id=b>x</b></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var a=document.getElementById('a'),b=document.getElementById('b'),r=[];a.addEventListener('k',function(){r.push('a')},{passive:true});b.addEventListener('k',function(){r.push('b')},{once:true});b.dispatchEvent(new Event('k',{bubbles:true}));b.dispatchEvent(new Event('k',{bubbles:true}));r.join()", "b,a,a");
    EV("var c=new AbortController(),n=0;window.addEventListener('s',function(){n++},{signal:c.signal});window.dispatchEvent(new Event('s'));c.abort();window.dispatchEvent(new Event('s'));n", "1");
    EV("var e=new Event('p',{cancelable:true});a.addEventListener('p',function(e){e.preventDefault()},{passive:true});var x=a.dispatchEvent(e);var f=new Event('q');a.addEventListener('q',function(e){e.preventDefault()});var g=new Event('t',{cancelable:true});a.addEventListener('t',function(e){e.returnValue=false});[x,a.dispatchEvent(f),f.defaultPrevented,a.dispatchEvent(g),g.defaultPrevented].join()", "true,true,false,false,true");
    page_close(p); font_shutdown();
}
static void t_dom_members(void) {
    page *p = open_page("<!DOCTYPE html><body><p id=p class=c>ab<b>x</b></p>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var p=document.getElementById('p'),t=p.firstChild;t.appendData('cd');t.insertData(0,'_');t.deleteData(1,1);t.replaceData(0,1,'>');[t.data,t.substringData(1,2),t.wholeText].join()", ">bcd,bc,>bcd");
    EV("var a=p.getAttributeNode('CLASS');p.className='d';var n=document.createAttribute('title');n.value='T';p.setAttributeNode(n);[a.value,a.ownerElement===p,p.title,p.attributes.length,p.attributes.getNamedItem('id').value,p.attributes['class']===a].join()", "d,true,T,3,p,true");
    EV("[document.getElementsByTagNameNS('*','b').length,p.lookupNamespaceURI(null),p.isDefaultNamespace('x')].join()", "1,http://www.w3.org/1999/xhtml,false");
    page_close(p); font_shutdown();
}
static void t_motion_events(void) {
    page *p = open_page("<!DOCTYPE html><style>@keyframes in{from{opacity:0}to{opacity:1}}#a.go{animation:in 0.5s ease 100ms 2}#t{opacity:0;transition:opacity .2s linear 50ms}#t.on{opacity:1}</style>"
        "<div id=a></div><div id=t></div><script>var log=[];['animationstart','animationend','transitionrun','transitionstart','transitionend'].forEach(function(n){"
        "document.addEventListener(n,function(e){log.push(e.target.id+':'+n+':'+(e.animationName||e.propertyName)+':'+e.elapsedTime)})});</script>", 0);
    CHECK(p != 0); if (!p) return;
    page_tick(p, 1);
    EV("a.className='go';t.className='on';log.length", "0");
    page_tick(p, 20); EV("log.join()", "t:transitionrun:opacity:0");
    page_tick(p, 100); EV("log.splice(0).join()", "t:transitionrun:opacity:0,t:transitionstart:opacity:0,a:animationstart:in:0");
    page_tick(p, 200); EV("log.splice(0).join()", "t:transitionend:opacity:0.2");
    page_tick(p, 900); EV("log.splice(0).join()", "a:animationend:in:1");
    page_close(p); font_shutdown();
}
static void t_fetch_objects(void) {
    page *p = open_page("<!DOCTYPE html><body>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var h=new Headers([['B','2'],['a',' 1 '],['set-cookie','x'],['set-cookie','y'],['b','3']]);[...h].map(String).join(';')+' '+h.getSetCookie().join()", "a,1;b,2, 3;set-cookie,x;set-cookie,y x,y");
    EV("var r=[];try{h.append('a b','1')}catch(e){r.push(e.name)}var q=new Request('https://e.x/p',{method:'post',body:'k',headers:{'Cookie':'1','X-A':'2'}});r.push(q.method,q.headers.get('cookie'),q.headers.get('x-a'),q.headers.get('content-type'));r.join()", "TypeError,POST,,2,text/plain;charset=UTF-8");
    EV("var n=[];[function(){new Request('https://e.x',{body:'1'})},function(){new Request('https://u:p@e.x')},function(){new Response('',{status:99})},function(){new Response('x',{status:204})}].forEach(function(f){try{f();n.push('ok')}catch(e){n.push(e.name)}});n.join()", "TypeError,TypeError,RangeError,TypeError");
    EV("var out='';var f=new FormData();f.append('k','v\\n2');var s=new Response(f);var c=s.clone();s.formData().then(function(d){out=d.get('k').length+' '+s.bodyUsed;return s.text()}).catch(function(e){out+=' '+e.name});c.text().then(function(t){out+=' '+/name=\"k\"/.test(t)});1", "1");
    page_tick(p, 5);
    EV("out", "4 true true TypeError");
    EV("var x=new XMLHttpRequest(),m=[];try{x.setRequestHeader('a','b')}catch(e){m.push(e.name)}try{x.open('TRACE','/')}catch(e){m.push(e.name)}x.open('get','/');try{x.setRequestHeader('(','b')}catch(e){m.push(e.name)}m.join()", "InvalidStateError,SecurityError,SyntaxError");
    page_close(p); font_shutdown();
}
static void t_background_clip(void) {
    page *p = open_page("<!DOCTYPE html><style>#g{background:linear-gradient(90deg,#f00,#00f);-webkit-background-clip:text;background-clip:text;color:transparent}#c{background:#0f0;background-clip:content-box}</style><div id=g><span id=s>x</span></div><div id=c>y</div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var g=getComputedStyle(document.getElementById('g'));[g.color,getComputedStyle(document.getElementById('s')).color,g.backgroundImage].join(' ').trim()", "rgb(255, 0, 0) rgb(255, 0, 0)");
    page_close(p); font_shutdown();
}
static void t_element_reactions(void) {
    page *p = open_page("<!DOCTYPE html><body><div id=out></div><script>var log='';customElements.define('x-a',class extends HTMLElement{"
        "connectedCallback(){log+='c';this.appendChild(document.createElement('input'))}disconnectedCallback(){log+='d'}});"
        "var el=document.createElement('x-a'),a=document.createElement('div'),b=document.createElement('div'),c=document.createElement('div');"
        "a.appendChild(el);b.appendChild(a);c.appendChild(b);document.getElementById('out').appendChild(c);"
        "var order='';customElements.define('x-child',class extends HTMLElement{connectedCallback(){window.provided=1;order+='c'}});"
        "customElements.define('x-parent',class extends HTMLElement{connectedCallback(){this.innerHTML='<x-child></x-child>';order+=window.provided?'p':'?'}});"
        "document.body.appendChild(document.createElement('x-parent'));order+='.';"
        "var seen=[];customElements.define('x-attr',class extends HTMLElement{static get observedAttributes(){return['name']}"
        "attributeChangedCallback(n,o,v){seen.push(o+'>'+v);if(o!==v)this.setAttribute(n,v)}});"
        "var xa=document.createElement('x-attr');xa.setAttribute('name','a');xa.setAttribute('name','b');</script>", 0);
    CHECK(p != 0); if (!p) return;
    page_tick(p, 1);
    EV("log+' '+el.childNodes.length", "c 1");
    EV("order", "cp.");
    EV("seen.join()", "null>a,a>a,a>b,b>b");
    EV("log='';document.body.appendChild(el);1", "1"); page_tick(p, 1); EV("log", "dc");
    EV("log='';el.remove();1", "1"); page_tick(p, 1); EV("log", "d");
    page_close(p); font_shutdown();
}

static void t_window(void) {
    page *p = open_page("<p id=x>x</p>", 0); CHECK(p != 0); if (!p) return;
    EV("location.href+' '+location.protocol+' '+location.host+' '+location.pathname+' '+location.search+' '+location.hash", "http://example.test/dir/page.html?q=1#frag http: example.test /dir/page.html ?q=1 #frag");
    EV("window===self && window.window===top", "true"); EV("navigator.appName.length>0 && navigator.userAgent.indexOf('Parallax')>=0", "true");
    EV("alert('hi'); confirm('yes?')+' '+confirm('no?')+' '+prompt('p','d')", "true false d!"); CHECK(!strcmp(alerts, "hi|"));
    EV("var n=0, s=''; var id=setInterval(function(){n++; if(n==3) clearInterval(id)}, 10); setTimeout(\"s+='str;'\", 5); setTimeout(function(){s+='fn;'}, 25); var z=setTimeout(function(){s+='NO'}, 1); clearTimeout(z); 1", "1");
    CHECK(page_next_timer_ms(p) >= 0); page_tick(p, 6); EV("s+n", "str;0"); page_tick(p, 100); EV("s+n", "str;fn;3"); CHECK(page_next_timer_ms(p) < 0);
    EV("setTimeout(function(){throw new Error('x')},0); 1", "1"); page_tick(p, 1); EV("1+1", "2");
    EV("document.cookie='a=1; path=/'; document.cookie='b=2'; document.cookie='a=3'; document.cookie", "b=2; a=3; a=1");
    EV("document.cookie='b=; max-age=0'; document.cookie", "a=3; a=1");
    EV("var i=new Image(); i.src='x.gif'; i.tagName", "IMG");
    EV("window.onresize=function(){}; typeof window.onresize", "function");
    EV("location.hash='new'; 1", "1"); CHECK(page_follow(p) == 0); EV("location.hash", "#new");
    EV("location='other.html'; 1", "1"); const char *u = page_pending_url(p, 0); CHECK(u && !strcmp(u, "http://example.test/dir/other.html"));
    EV("location.href='file:///etc/passwd'; 1", "1"); CHECK(page_follow(p) == 0);
    page_close(p);
}
static void t_scripts(void) {
    page *p = open_page("<html><head><script>var order='h;'; window.onload=function(){order+='onload;'}</script></head><body><div id=d></div>"
        "<script>document.write('<p id=w>written</p>'); document.write('<scr'+'ipt>order+=\"w;\"</scr'+'ipt>'); order+='1;';</script>"
        "<script type=\"text/vbscript\">order+='NO'</script><script language=\"JavaScript1.2\">order+='2;'; document.getElementById('d').innerHTML='ok'</script>"
        "<script>syntax error here(</script><script>undefinedFunction()</script><script>order+='3;'</script><noscript><p id=ns>no</p></noscript></body></html>", 0);
    CHECK(p != 0); if (!p) return;
    EV("order", "h;1;w;2;3;onload;"); EV("document.getElementById('w').innerHTML", "written"); EV("document.getElementById('d').innerHTML", "ok");
    EV("document.readyState", "complete");
    EV("document.open(); document.write('<h1>new</h1>'); document.close(); document.body.innerHTML", "<h1>new</h1>");
    page_close(p);
    p = open_page("<body><script src=\"data:text/javascript,var%20ext%3D7%3B\"></script></body>", 0); CHECK(p != 0); if (!p) return; EV("ext", "7"); page_close(p);
    p = open_page("<body><script>var seen=document.getElementById('later'); var cnt=document.body.childNodes.length; document.write('<table id=t><tr><td>')</script>zelle<script>document.write('</td></tr></table>')</script><p id=later>x</p>"
        "<script>document.write('<di'); </script>v id=split>s</div><script>document.write('<!--')</script><b id=hidden>h</b>-->", 0); CHECK(p != 0); if (!p) return;
    EV("String(seen)+cnt", "null1"); EV("document.getElementById('t').rows[0].cells[0].innerHTML.indexOf('zelle')>=0", "true"); EV("document.getElementById('later').parentNode===document.body", "true");
    EV("document.getElementById('split').innerHTML", "s"); EV("String(document.getElementById('hidden'))", "null"); page_close(p);
    p = open_page("<head><script defer>var late=document.getElementById('z').id</script><script>var early=String(document.getElementById('z'))</script></head><body><div id=z></div>", 0); CHECK(p != 0); if (!p) return; EV("early+late", "nullz"); page_close(p);
    p = open_page("<body><script>var i=0; while(true) i++;</script><script>var after=1</script></body>", 0); CHECK(p != 0); if (!p) return; EV("after", "1"); page_close(p);
}

static void t_frames(void) {
    char tmpl[] = "/tmp/parallax-frames-XXXXXX"; CHECK(mkdtemp(tmpl) != 0); char path[256];
    struct { const char *n, *h; } files[] = {
        { "set.html", "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Frameset//EN\"><html><head><title>F</title></head><frameset cols=\"100,*\"><frame name=nav src=nav.html><frameset rows=\"50%,50%\"><frame name=main src=a.html><frame name=low src=set.html></frameset><noframes><body>no</body></noframes></frameset></html>" },
        { "nav.html", "<body bgcolor=\"#ff0000\" style=\"margin:0\"><a href=b.html target=main style=\"display:block;height:20px\">go</a></body>" },
        { "a.html", "<title>A</title><body bgcolor=\"#00ff00\">a</body>" },
        { "b.html", "<title>B</title><body bgcolor=\"#0000ff\">b</body>" },
        { "if.html", "<body style=\"margin:0\"><iframe src=a.html width=100 height=60 frameborder=0></iframe><p>x</p></body>" } };
    for (int i = 0; i < 5; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, files[i].n); FILE *f = fopen(path, "w"); CHECK(f != 0); if (!f) return; fputs(files[i].h, f); fclose(f); }
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; o.js = 1;
    page *p = page_open(&o); snprintf(path, sizeof path, "%s/set.html", tmpl); CHECK(page_load(p, path)); page_layout(p, 404, 204);
    CHECK((page_frame_count(p)) == 3); int r[4]; page *nav = page_frame(p, 0, r); CHECK(r[0] == 0 && r[1] == 0 && r[2] == 96 && r[3] == 204);
    page *mn = page_frame(p, 1, r); CHECK(r[0] == 100 && r[1] == 0 && r[2] == 304 && r[3] == 98); page *low = page_frame(p, 2, r); CHECK(r[1] == 102);
    CHECK(nav && mn && low); if (!nav || !mn || !low) { page_close(p); return; }
    CHECK(!strcmp(page_title(mn), "A")); CHECK((page_frame_count(low)) == 0);
    canvas cv; CHECK(rd_canvas_init(&cv, 404, 204)); page_render(p, &cv, 0, 0);
    CHECK((cv.px[50 * 404 + 50] & 0xffffff) == 0xff0000); CHECK((cv.px[50 * 404 + 250] & 0xffffff) == 0x00ff00); CHECK((cv.px[50 * 404 + 98] & 0xffffff) == 0xc0c0c0);
    page_click(p, 10, 10); CHECK(page_pending_url(p, 0) != 0); CHECK(page_follow(p) == 1); CHECK(!strcmp(page_title(page_frame(p, 1, 0)), "B")); CHECK(!strcmp(page_title(p), "F"));
    page_render(p, &cv, 0, 0); CHECK((cv.px[50 * 404 + 250] & 0xffffff) == 0x0000ff);
    snprintf(path, sizeof path, "%s/if.html", tmpl); CHECK(page_load(p, path)); page_layout(p, 404, 204); CHECK((page_frame_count(p)) == 1);
    page_frame(p, 0, r); if (getenv("MEMDBG")) fprintf(stderr, "iframe %d %d %d %d\n", r[0], r[1], r[2], r[3]); CHECK(r[0] == 0 && r[1] == 0 && r[2] == 100 && r[3] == 60); page_render(p, &cv, 0, 0); CHECK((cv.px[30 * 404 + 50] & 0xffffff) == 0x00ff00);
    char out[64]; CHECK(page_eval(p, "var f=document.getElementsByTagName('iframe')[0]; f.parentNode.removeChild(f); 1", out, sizeof out)); page_render(p, &cv, 0, 0); CHECK((page_frame_count(p)) == 0);
    rd_canvas_free(&cv); page_close(p);
    for (int i = 0; i < 5; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, files[i].n); remove(path); } remove(tmpl);
    font_shutdown();
}
void t_scrollpaint(void);
void t_acid_regressions(void);
void t_css_base(void);
void t_gif_anim(void);
void t_history(void);
void t_cjk(void);
void t_forms_object(void);
void t_host_view(void);
void t_cookie_rules(void);
void t_after_head(void);
void t_nul_script(void);
void t_dom_ifaces(void);
void t_img_events(void);
void t_hit_layers(void);
void t_dyn_script(void);
void t_suggest_apis(void);
void t_comments(void);
void t_hover_menu(void);
void t_select_popup(void);
void t_editing(void);
void t_scrollbox(void);
void t_listbox_file(void);
void t_xml_popup(void);
void t_media(void);
void t_media_wav(void);
void t_css_quoted_url(void);
void t_html5_parser(void);
void t_html5_dom(void);
void t_css3(void); void t_css_modern(void); void t_shadow(void); void t_paint_effects(void);
static int busy_calls, busy_stop_after;
static int on_busy(void *u) { (void)u; return ++busy_calls >= busy_stop_after; }
static void t_busy(void) {
    static const char *const src[] = { "<script>var a=[];for(;;){a[0]=1}</script>", "<script>var i=0;for(;;){i++}</script>" };
    for (int k = 0; k < 2; k++) {
        page_opts o; memset(&o, 0, sizeof o); o.js = 1; o.js_ops_limit = 4000000000u; o.on_busy = on_busy; busy_calls = 0; busy_stop_after = 2;
        page *p = page_open(&o); CHECK(p != 0); if (!p) return;
        CHECK(page_set_html(p, "about:blank", src[k], (uint32_t)strlen(src[k]))); CHECK(busy_calls == 2);
        page_close(p);
    }
}
static void t_body_overflow(void) {
    static const char h[] = "<!DOCTYPE html><style>html,body{height:100%;margin:0}body{overflow-y:scroll}div{height:900px}</style><body><div></div>";
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); CHECK(p && page_set_html(p, "about:blank", h, sizeof h - 1)); if (!p) return;
    page_layout(p, 400, 300); CHECK(page_doc_height(p) == 900); page_set_scroll(p, 0, 200); int x = 0, y = 0; page_scroll(p, &x, &y); CHECK(y == 200); page_close(p);
}
static void t_typed_inputs(void) {
    static const char h[] = "<!DOCTYPE html><input id=s type=search><input id=e type=email><input id=u type=url><input id=t type=tel><input id=n type=number><input id=x type=unknown><input id=c type=checkbox>";
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); CHECK(p && page_set_html(p, "about:blank", h, sizeof h - 1)); if (!p) return; page_layout(p, 800, 300);
    for (const char *id = "seutnxc"; *id; id++) { char js[96]; snprintf(js, sizeof js, "document.getElementById('%c').focus()", *id); page_eval(p, js, 0, 0); page_key(p, '7', '7', 0, 1); page_key(p, '7', '7', 0, 0); }
    EV("['s','e','u','t','n','x','c'].map(function(i){return document.getElementById(i).value}).join()", "7,7,7,7,7,7,on"); page_close(p);
}
static char t_ext_url[256];
static int t_ext_play(void *ui, const char *url) { (void)ui; snprintf(t_ext_url, sizeof t_ext_url, "%s", url); return 1; }
static void t_external_player(void) {
    static const char h[] = "<!DOCTYPE html><video id=v src=a.mp4></video><script>var v=document.getElementById('v'),log=[];['play','pause','ended','loadedmetadata'].forEach(function(t){v.addEventListener(t,function(){log.push(t)})});v.play()</script>";
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; o.play_external = t_ext_play; page *p = page_open(&o); CHECK(p && page_set_html(p, "http://x.invalid/d/", h, sizeof h - 1)); if (!p) return;
    page_layout(p, 400, 300); page_tick(p, 1); page_tick(p, 1); CHECK(!strcmp(t_ext_url, "http://x.invalid/d/a.mp4"));
    double seek; CHECK(page_external_sync(p, 2.5, 60, &seek) == 1 && seek < 0); page_tick(p, 1); EV("[v.paused,v.currentTime,v.duration].join()", "false,2.5,60");
    page_eval(p, "v.currentTime=30;v.pause()", 0, 0); CHECK(page_external_sync(p, 2.6, 60, &seek) == 0 && seek == 30); page_external_end(p, 31, 1); page_tick(p, 1);
    EV("log.join()", "play,loadedmetadata,pause,ended"); CHECK(page_external_sync(p, 0, 0, &seek) == -1); page_close(p);
}
static size_t t_load(const char *path, uint8_t *d, size_t cap) { FILE *f = fopen(path, "rb"); if (!f) return 0; size_t n = fread(d, 1, cap, f); fclose(f); return n; }
static void t_mse(void) {
    static uint8_t v[65536], v2[65536], a[65536]; size_t nv = t_load("tests/media/v.mp4", v, sizeof v), n2 = t_load("tests/media/v2.mp4", v2, sizeof v2), na = t_load("tests/media/a.mp4", a, sizeof a);
    CHECK(nv && n2 && na); mse *s = mse_new(); if (!s) return;
    int vb = mse_add_buffer(s, "video/mp4; codecs=\"avc1.64000a\""), ab = mse_add_buffer(s, "audio/mp4; codecs=\"mp4a.40.2\""); CHECK(vb == 0 && ab == 1); CHECK(mse_add_buffer(s, "video/webm; codecs=\"vp9\"") < 0); CHECK(!mse_type_supported("video/mp4; codecs=\"av01.0.04M.08\"") && !mse_type_supported("audio/mp4; codecs=\"opus\"") && mse_type_supported("video/mp4; codecs=\"avc1.4D401E\"; width=640")); CHECK(mse_type_supported("video/mp4; codecs=\"avc1.4D401F\"; width=1280; height=720; framerate=30; eotf=bt709") && !mse_type_supported("video/mp4; codecs=\"avc1.4D401F\"; framerate=60") && !mse_type_supported("video/mp4; codecs=\"avc1.640028\"; width=1920") && !mse_type_supported("video/mp4; codecs=\"avc1.4D401F\"; eotf=smpte2084"));
    double r[32]; CHECK(mse_buffered(s, -1, r, 16) == 0);
    for (size_t o = 0; o < nv; o += 100) CHECK(mse_append(s, vb, v + o, nv - o < 100 ? nv - o : 100) == 0);
    CHECK(mse_buffered(s, vb, r, 16) == 1 && r[0] < 0.01 && r[1] > 2.9 && r[1] < 3.1);
    CHECK(mse_buffered(s, -1, r, 16) == 0);
    CHECK(mse_append(s, ab, a, na) == 0); CHECK(mse_buffered(s, -1, r, 16) == 1 && r[1] > 2.9);
    media *m = mse_media(s); int w, h, hv, ha; double dur; media_info(m, &w, &h, &dur, &hv, &ha); CHECK(w == 96 && h == 64 && hv && ha && dur > 2.9);
    CHECK(media_buffered_end(m, 1) > 2.9 && media_buffered_end(m, 10) == 10);
    CHECK(media_frame(m, 0, 96, 64) != 0); CHECK(media_frame(m, 2.5, 96, 64) != 0); CHECK(media_frame(m, 0.5, 96, 64) != 0);
    int16_t pcm[2048]; CHECK(media_audio(m, pcm, 1024) == 1024);
    mse_remove(s, vb, 0, 1); CHECK(mse_buffered(s, vb, r, 16) == 1 && r[0] > 0.9 && r[0] < 1.2); CHECK(media_frame(m, 1.5, 96, 64) != 0);
    CHECK(mse_append(s, vb, v2, n2) == 0); CHECK(mse_buffered(s, vb, r, 16) == 1 && r[0] < 0.01); CHECK(media_frame(m, 0.2, 128, 96) != 0); CHECK(media_frame(m, 2.8, 128, 96) != 0);
    for (size_t o = 8; o < nv; o += 37) { uint8_t keep = v[o]; v[o] ^= 0xff; mse *x = mse_new(); int k = mse_add_buffer(x, "video/mp4"); mse_append(x, k, v, nv); media *mm = mse_media(x); media_frame(mm, 1, 32, 32); media_close(mm); mse_release(x); v[o] = keep; }
    mse_end(s, 1); CHECK(mse_media_ended(m)); media_close(m); mse_release(s);
    static uint8_t v3[65536], want[128 * 96 * 4]; size_t n3 = t_load("tests/media/v3.mp4", v3, sizeof v3); CHECK(n3);
    mse *ref = mse_new(); mse_add_buffer(ref, "video/mp4"); CHECK(mse_append(ref, 0, v3, n3) == 0); media *rm = mse_media(ref);
    const uint8_t *px = media_frame(rm, 3.5, 128, 96); CHECK(px != 0); if (px) memcpy(want, px, sizeof want);
    mse *q = mse_new(); mse_add_buffer(q, "video/mp4"); CHECK(mse_append(q, 0, v, nv) == 0); media *qm = mse_media(q);
    CHECK(media_frame(qm, 0.1, 128, 96) != 0); CHECK(media_frame(qm, 0.5, 128, 96) != 0);
    CHECK(mse_append(q, 0, v3, n3) == 0); CHECK(mse_buffered(q, 0, r, 16) == 1 && r[1] > 3.9);
    for (double t = 0.6; t < 3.5; t += 0.1) media_frame(qm, t, 128, 96);
    px = media_frame(qm, 3.5, 128, 96); CHECK(px && !memcmp(px, want, sizeof want));
    media_info(qm, &w, &h, &dur, &hv, &ha); CHECK(w == 128 && h == 96);
    media_close(qm); mse_release(q); media_close(rm); mse_release(ref);
}
static void t_post(void) {
    char tmpl[] = "/tmp/parallax-post-XXXXXX"; CHECK(mkdtemp(tmpl) != 0); char path[256];
    static const struct { const char *n, *h; } files[] = {
        { "child.html", "<script>onmessage=function(e){parent.postMessage({back:e.data.n,top:top===parent},'*')};parent.postMessage({n:1},'*');parent.postMessage('lost','http://elsewhere.invalid')</script>" },
        { "main.html", "<iframe id=f src=child.html style=display:none></iframe><script>var log=[];addEventListener('message',function(e){log.push(JSON.stringify(e.data));if(e.data.n===1){log.push(e.source===document.getElementById('f').contentWindow);e.source.postMessage({n:2},'*')}})</script>" } };
    for (int i = 0; i < 2; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, files[i].n); FILE *o = fopen(path, "w"); CHECK(o != 0); if (!o) return; fputs(files[i].h, o); fclose(o); }
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); snprintf(path, sizeof path, "%s/main.html", tmpl); CHECK(p && page_load(p, path)); if (!p) return;
    page_layout(p, 400, 300); for (int i = 0; i < 6; i++) page_tick(p, 1);
    EV("log.join(' ')", "{\"n\":1} true {\"back\":2,\"top\":true}");
    page_close(p);
    for (int i = 0; i < 2; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, files[i].n); remove(path); } remove(tmpl);
}
static void t_timer_ids(void) {
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); if (!p) return;
    static const char h[] = "<script>var got='',x=new XMLHttpRequest();x.open('GET','data:text/plain,ok');x.onloadend=x.onload=x.onerror=function(){got='done'};x.send();clearTimeout();clearTimeout(undefined);clearTimeout(0);clearInterval(null);setTimeout(function(){},0)</script>";
    CHECK(page_set_html(p, "about:t", h, sizeof h - 1)); for (int i = 0; i < 4; i++) page_tick(p, 5); EV("got", "done"); page_close(p);
}
static void t_incremental(void) {
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); if (!p) return;
    static const char h[] = "<style>i{display:inline-block;height:5px}span:empty{display:none}</style><div id=w style='width:100px'><div id=c><i id=i></i></div><span id=t>a</span></div>"
        "<script>function g(x){return document.getElementById(x)}function m(){return [g('c').offsetWidth,g('i').offsetWidth,g('t').offsetWidth>0,getComputedStyle(g('c')).color].join(' ')}</script>";
    CHECK(page_set_html(p, "about:t", h, sizeof h - 1)); page_layout(p, 400, 300);
    EV("m()", "100 0 true rgb(0, 0, 0)");
    EV("g('w').style.width='200px';g('w').style.color='red';g('i').style.width='30px';m()", "200 30 true rgb(255, 0, 0)");
    EV("g('w').setAttribute('style','width:150px');g('t').textContent='bbbbbbbb';m()", "150 30 true rgb(0, 0, 0)");
    EV("g('t').firstChild.data='c';g('i').style.cssText='width:7px';m()", "150 7 true rgb(0, 0, 0)");
    EV("g('t').textContent='';m()", "150 7 false rgb(0, 0, 0)");
    EV("for(var k=0;k<3000;k++){g('i').style.width=(k%50)+'px';m()}m()", "150 49 false rgb(0, 0, 0)");
    page_close(p);
}
static void t_named_and_links(void) {
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); if (!p) return;
    static const char h[] = "<base href='http://h.example/base/'><div id=box></div><form name=fm></form><a id=l href='http://u:p@h.example:8080/a?c=1#d'></a><script></script>";
    CHECK(page_set_html(p, "about:t", h, sizeof h - 1));
    EV("[box.id,typeof box,typeof nothing_here,fm.tagName].join()", "box,object,undefined,FORM");
    EV("(function(){var box=5;return box})()", "5");
    EV("[l.protocol,l.hostname,l.port,l.pathname,l.search,l.hash,l.host].join()", "http:,h.example,8080,/a,?c=1,#d,h.example:8080");
    EV("l.search='?z=2';l.pathname='/q';l.href", "http://u:p@h.example:8080/q?z=2#d");
    EV("var r=document.createElement('a');r.href='y.html';[r.pathname,document.baseURI].join()", "/base/y.html,http://h.example/base/");
    EV("[new URL('file:///x/y').href,new URL('/b/','file:///tmp/a').href].join()", "file:///x/y,file:///b/");
    EV("var a=[1,,3];a.unshift(0,0);a.length+' '+a.join()+' '+(3 in a)", "5 0,0,1,,3 false");
    EV("var a=[1,2,3,4];var d=a.splice(1,2,7,8,9);a.join()+'|'+d.join()", "1,7,8,9,4|2,3");
    EV("var a=[1,2,3,4];var d=a.splice(0,3);a.join()+'|'+d.join()+'|'+a.length", "4|1,2,3|1");
    EV("[[1,,3].indexOf(undefined),[1,,3].concat([4]).length,Object.freeze([1]).length]", "-1,4,1");
    EV("var f=Object.freeze([1,2]),e='';try{f.unshift(0)}catch(x){e=x.name}try{f.splice(0,1)}catch(x){e+=x.name}e+' '+f.join()", "TypeErrorTypeError 1,2");
    EV("var o=Object.freeze({a:1}),g={get b(){return 2}};o.a=5;g.b=9;o.a+' '+g.b", "1 2");
    page_close(p);
}
void t_domjs_new(void) {
    t_named_and_links();
    t_controls_and_wrapping();
    t_end_states();
    t_element_reactions();
    t_sticky();
    t_observers();
    t_decoration();
    t_events_api();
    t_late_builtins();
    t_url();
    t_background_clip();
    t_fetch_objects();
    t_motion_events();
    t_dom_members();
    t_listeners();
    t_incremental();
    t_timer_ids();
    t_busy();
    t_post();
    t_body_overflow();
    t_typed_inputs();
    t_external_player();
    t_mse();
    for (g_stress = 0; g_stress < 2; g_stress++) { t_tree(); t_style(); t_forms(); t_events(); t_maps(); t_input(); t_window(); t_scripts(); }
    g_stress = 0; t_scrollpaint(); t_acid_regressions(); t_css_base(); t_gif_anim(); t_history(); t_cjk(); t_forms_object(); t_host_view(); t_cookie_rules(); t_after_head(); t_nul_script(); t_dom_ifaces(); t_img_events(); t_hit_layers(); t_dyn_script(); t_suggest_apis(); t_comments(); t_hover_menu(); t_select_popup(); t_editing(); t_scrollbox(); t_listbox_file(); t_xml_popup(); t_media(); t_media_wav(); t_css_quoted_url(); t_html5_parser(); t_html5_dom(); t_css3(); t_css_modern(); t_shadow(); t_paint_effects(); if (getenv("MEMDBG")) fprintf(stderr, "mem before frames %zu\n", (size_t)mem_total()); t_frames(); if (getenv("MEMDBG")) for (int i = 0; i < MEM_N; i++) fprintf(stderr, "tag %d: %zu\n", i, g_mem.cur[i]);
}
void t_scrollpaint(void) {
    static const char *html = "<body style=\"margin:0\"><div style=height:120px></div><p style=\"margin:0;font:16px serif;background:#ccc\">Text <u>unter</u> dem Falz</p><ul><li>a</ul><input type=text value=abc><input type=radio checked>"
        "<img src=\"data:image/gif;base64,R0lGODlhAQABAIAAAP8AAAAAACwAAAAAAQABAAACAkQBADs=\" width=30 height=20><div style=\"height:40px;width:60px;background:url(data:image/gif;base64,R0lGODlhAQABAIAAAP8AAAAAACwAAAAAAQABAAACAkQBADs=)\"></div><select><option>opt</select><button>knopf</button><div style=height:400px></div>";
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; page *p = page_open(&o); CHECK(p != 0); if (!p) return; page_set_viewport(p, 300, 500); CHECK(page_set_html(p, "about:blank", html, (uint32_t)strlen(html)));
    canvas a, b; CHECK(rd_canvas_init(&a, 300, 500) && rd_canvas_init(&b, 300, 300)); page_render(p, &a, 0, 0); page_render(p, &b, 0, 100);
    int diff = 0, ink = 0; for (int y = 0; y < 300; y++) for (int x = 0; x < 300; x++) { if (a.px[(y + 100) * 300 + x] != b.px[y * 300 + x]) diff++; if ((b.px[y * 300 + x] & 0xffffff) != 0xffffff) ink++; }
    CHECK(diff == 0); CHECK(ink > 2000);
    rd_canvas_free(&a); rd_canvas_free(&b); page_close(p); font_shutdown();
}
void t_acid_regressions(void) {
    static const char *html = "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\"><link rel=\"appendix stylesheet\" href=\"data:text/css,%23k%7Bbackground%3A%23008000%7D\">"
        "<style>body{margin:0}div{width:20px;height:20px}#r{position:relative;width:200px}#a{position:absolute;left:40px;top:0;background:blue}"
        "#t{display:table;background:black}object{vertical-align:top}</style>"
        "<div id=r><div id=a></div></div><div id=k></div><div id=t></div><object data=\"data:application/x-unknown,X\"><object data=\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR42mP4%2F58BAAT%2FAf9jgNErAAAAAElFTkSuQmCC\" width=20 height=20>ersatz</object></object>";
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; page *p = page_open(&o); CHECK(p != 0); if (!p) return; CHECK(page_set_html(p, "about:blank", html, (uint32_t)strlen(html)));
    canvas cv; CHECK(rd_canvas_init(&cv, 200, 100)); page_render(p, &cv, 0, 0);
    CHECK((cv.px[10 * 200 + 50] & 0xffffff) == 0x0000ff);
    CHECK((cv.px[30 * 200 + 10] & 0xffffff) == 0x008000);
    CHECK((cv.px[50 * 200 + 10] & 0xffffff) == 0x000000);
    CHECK((cv.px[70 * 200 + 10] & 0xffffff) == 0xffff00);
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_css_base(void) {
    char tmpl[] = "/tmp/parallax-css-XXXXXX"; CHECK(mkdtemp(tmpl) != 0); char path[256];
    snprintf(path, sizeof path, "%s/sub", tmpl); CHECK(mkdir(path, 0700) == 0);
    static const unsigned char gif[] = { 'G','I','F','8','9','a',1,0,1,0,0x80,0,0, 255,0,0, 0,0,0, 0x2c,0,0,0,0,1,0,1,0,0, 2,2,0x44,1,0, 0x3b };
    struct { const char *n; const void *d; size_t l; } f[] = {
        { "sub/r.gif", gif, sizeof gif }, { "sub/a.css", "/* url(x) */ @import 'b.css'; div{height:10px} #a{background:url( r.gif )}", 0 },
        { "sub/b.css", "#b{background:url(\"r.gif\")}", 0 }, { "i.html", "<body style=margin:0><link rel=stylesheet href=sub/a.css><div id=a></div><div id=b></div>", 0 } };
    for (int i = 0; i < 4; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, f[i].n); FILE *o = fopen(path, "wb"); CHECK(o != 0); if (!o) return; fwrite(f[i].d, 1, f[i].l ? f[i].l : strlen(f[i].d), o); fclose(o); }
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; page *p = page_open(&o); snprintf(path, sizeof path, "%s/i.html", tmpl); CHECK(page_load(p, path));
    canvas cv; CHECK(rd_canvas_init(&cv, 40, 30)); page_render(p, &cv, 0, 0); CHECK((cv.px[5 * 40 + 5] & 0xffffff) == 0xff0000); CHECK((cv.px[15 * 40 + 5] & 0xffffff) == 0xff0000);
    rd_canvas_free(&cv); page_close(p); font_shutdown();
    for (int i = 0; i < 4; i++) { snprintf(path, sizeof path, "%s/%s", tmpl, f[i].n); remove(path); } snprintf(path, sizeof path, "%s/sub", tmpl); remove(path); remove(tmpl);
}
void t_gif_anim(void) {
    static const unsigned char gif[] = { 'G','I','F','8','9','a',1,0,1,0,0x80,0,0, 255,0,0, 0,0,255, 0x21,0xff,11,'N','E','T','S','C','A','P','E','2','.','0',3,1,0,0,0,
        0x21,0xf9,4,0,20,0,0,0, 0x2c,0,0,0,0,1,0,1,0,0, 2,2,0x44,1,0, 0x21,0xf9,4,0,20,0,0,0, 0x2c,0,0,0,0,1,0,1,0,0, 2,2,0x4c,1,0, 0x3b };
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char html[512] = "<body style=margin:0><img width=20 height=20 src=\"data:image/gif;base64,"; size_t n = strlen(html);
    for (size_t i = 0; i < sizeof gif; i += 3) { unsigned v = (unsigned)gif[i] << 16 | (i + 1 < sizeof gif ? gif[i + 1] << 8 : 0) | (i + 2 < sizeof gif ? gif[i + 2] : 0); html[n++] = b64[v >> 18]; html[n++] = b64[v >> 12 & 63]; html[n++] = i + 1 < sizeof gif ? b64[v >> 6 & 63] : '='; html[n++] = i + 2 < sizeof gif ? b64[v & 63] : '='; }
    strcpy(html + n, "\">");
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; page *p = page_open(&o); CHECK(p != 0); if (!p) return; CHECK(page_set_html(p, "about:blank", html, (uint32_t)strlen(html)));
    canvas cv; CHECK(rd_canvas_init(&cv, 20, 20)); page_render(p, &cv, 0, 0); CHECK((cv.px[5 * 20 + 5] & 0xffffff) == 0xff0000); CHECK(!page_needs_paint(p)); CHECK(page_next_timer_ms(p) == 200);
    CHECK(page_tick(p, 100) == 0); CHECK(page_tick(p, 150) == 1 && page_needs_paint(p)); page_render(p, &cv, 0, 0); CHECK((cv.px[5 * 20 + 5] & 0xffffff) == 0x0000ff);
    page_tick(p, 200); page_render(p, &cv, 0, 0); CHECK((cv.px[5 * 20 + 5] & 0xffffff) == 0xff0000);
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
static char g_opened[256]; static void on_open_win(void *u, const char *url, const char *name) { (void)u; snprintf(g_opened, sizeof g_opened, "%s|%s", url, name); }
void t_history(void) {
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; o.on_open = on_open_win; page *p = page_open(&o); CHECK(p != 0); if (!p) return;
    CHECK(page_load(p, "data:text/html,<title>1</title>")); CHECK(page_load(p, "data:text/html,<title>2</title>")); CHECK(page_load(p, "data:text/html,<title>3</title>"));
    char out[64]; CHECK(page_eval(p, "history.length", out, sizeof out) && !strcmp(out, "3"));
    CHECK(page_history(p, -1) && !strcmp(page_title(p), "2")); CHECK(page_eval(p, "history.back(); 1", out, sizeof out)); CHECK(page_pending_url(p, 0) != 0); CHECK(page_follow(p) && !strcmp(page_title(p), "1"));
    CHECK(!page_history(p, -1)); CHECK(page_eval(p, "history.go(2); 1", out, sizeof out)); CHECK(page_follow(p) && !strcmp(page_title(p), "3"));
    CHECK(page_history(p, -2) && page_load(p, "data:text/html,<title>4</title>")); CHECK(page_history_length(p) == 2); CHECK(!page_history(p, 1));
    g_opened[0] = 0; CHECK(page_eval(p, "window.open('data:text/html,x','new','width=1')+''", out, sizeof out) && !strcmp(out, "[object Object]")); CHECK(!strcmp(g_opened, "data:text/html,x|new"));
    page_close(p); font_shutdown();
}
void t_cjk(void) {
    static const struct { const char *label, *in; uint32_t n; const char *want; } c[] = {
        { "shift_jis", "\223\372\226\173\214\352\203\145\203\114\203\130\203\147\040\261\262", 17, "\346\227\245\346\234\254\350\252\236\343\203\206\343\202\255\343\202\271\343\203\210\040\357\275\261\357\275\262" },
        { "euc-jp", "\306\374\313\334\270\354\245\306\245\255\245\271\245\310\040\216\261\216\262", 19, "\346\227\245\346\234\254\350\252\236\343\203\206\343\202\255\343\202\271\343\203\210\040\357\275\261\357\275\262" },
        { "iso-2022-jp", "\033\044\102\106\174\113\134\070\154\045\106\045\055\045\071\045\110\033\050\102\040\141\142\143", 24, "\346\227\245\346\234\254\350\252\236\343\203\206\343\202\255\343\202\271\343\203\210\040\141\142\143" },
        { "gb2312", "\326\320\316\304\315\370\322\263\262\342\312\324", 12, "\344\270\255\346\226\207\347\275\221\351\241\265\346\265\213\350\257\225" },
        { "big5", "\301\143\305\351\244\244\244\345\272\364\255\266", 12, "\347\271\201\351\253\224\344\270\255\346\226\207\347\266\262\351\240\201" },
        { "euc-kr", "\307\321\261\271\276\356\040\300\245\040\306\344\300\314\301\366", 16, "\355\225\234\352\265\255\354\226\264\040\354\233\271\040\355\216\230\354\235\264\354\247\200" },
    };
    for (int i = 0; i < 6; i++) { strbuf o; strbuf_init(&o, MEM_PARSE); CHECK(charset_known(c[i].label)); CHECK(charset_decode_page((const uint8_t *)c[i].in, c[i].n, c[i].label, &o, 0)); CHECK(o.len == strlen(c[i].want) && !memcmp(strbuf_cstr(&o), c[i].want, o.len)); strbuf_free(&o); }
    strbuf o; strbuf_init(&o, MEM_PARSE); CHECK(charset_decode_page((const uint8_t *)"\201<p>\377", 5, "shift_jis", &o, 0)); CHECK(strstr(strbuf_cstr(&o), "<p>") != 0); strbuf_free(&o);
}
static void t_multipart_case(const char *html, const char *want) {
    page *p = open_page(html, 0); CHECK(p != 0); if (!p) return; char out[16]; CHECK(page_eval(p, "document.forms[0].submit(); 1", out, sizeof out));
    const char *body = 0; const char *u = page_pending_url(p, &body); CHECK(u && body && strstr(body, want)); page_close(p);
}
void t_forms_object(void) {
    t_multipart_case("<form method=post enctype=multipart/form-data action=http://h.test/x><input name=a value='x y&amp;z'><input type=file name=f></form>", "name=\"a\"\r\n\r\nx y&z\r\n--");
    t_multipart_case("<form method=post enctype=multipart/form-data action=http://h.test/x><input type=file name=f></form>", "name=\"f\"; filename=\"\"\r\nContent-Type: application/octet-stream\r\n\r\n\r\n--");
    t_multipart_case("<form method=post action=http://h.test/x><input name=a value='x y'></form>", "a=x+y");
    page *p = open_page("<body style=margin:0><object data=\"data:text/html,<body bgcolor=red></body>\" type=text/html width=50 height=40>ersatz</object>", 0); CHECK(p != 0); if (!p) return;
    CHECK(page_frame_count(p) == 1); page_close(p);
    p = open_page("<body style=margin:0><object data=missing.html type=text/html><div id=fb style=\"width:30px;height:30px;background:blue\"></div></object>", 0); CHECK(p != 0); if (!p) return;
    CHECK(page_frame_count(p) == 0); canvas cf; CHECK(rd_canvas_init(&cf, 40, 40)); page_render(p, &cf, 0, 0); CHECK((cf.px[5 * 40 + 5] & 0xffffff) == 0x0000ff); rd_canvas_free(&cf); page_close(p);
    p = open_page("<body style=margin:0><object data=\"data:text/html,<body bgcolor=red></body>\" type=text/html width=50 height=40>ersatz</object>", 0); CHECK(p != 0); if (!p) return;
    canvas cv; CHECK(rd_canvas_init(&cv, 80, 60)); page_render(p, &cv, 0, 0); CHECK((cv.px[20 * 80 + 25] & 0xffffff) == 0xff0000); rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_host_view(void) {
    page *p = open_page("<body style=margin:0><div style=\"width:1200px;height:100px\"></div><div style=\"width:300px;text-align:center\"><span id=s>mitte</span></div><a id=a href=x.html>link</a><input id=i>", 0); CHECK(p != 0); if (!p) return;
    canvas cv; CHECK(rd_canvas_init(&cv, 400, 300)); page_render(p, &cv, 0, 0); rd_canvas_free(&cv); CHECK(page_doc_width(p) == 1200);
    char out[64]; CHECK(page_eval(p, "var s=document.getElementById('s'); String(Math.abs(s.offsetLeft+s.offsetWidth/2-150)<3)", out, sizeof out) && !strcmp(out, "true"));
    double r[4]; CHECK(!page_focus_rect(p, r)); CHECK(page_eval(p, "document.getElementById('i').focus(); 1", out, sizeof out)); CHECK(page_focus_rect(p, r) && r[2] > 50);
    CHECK(page_key(p, 65, 'a', 0, 1) == 1); CHECK(page_key(p, 34, 0, 0, 1) == 0);
    page_close(p); font_shutdown();
}
void t_cookie_rules(void) {
    cookie_jar j; cookie_jar_init(&j); strbuf o; strbuf_init(&o, MEM_NET);
    CHECK(!cookie_store(&j, "x=1; Domain=evil.test", "www.example.com", "/", 1, 0, 1000));
    CHECK(!cookie_store(&j, "x=1; Domain=com", "www.example.com", "/", 1, 0, 1000));
    CHECK(!cookie_store(&j, "x=1; Domain=ample.com", "www.example.com", "/", 1, 0, 1000));
    CHECK(cookie_store(&j, "d=1; Domain=.example.com; Path=/", "www.example.com", "/a/b", 1, 0, 1000));
    CHECK(cookie_store(&j, "h=2; HttpOnly", "www.example.com", "/a/b", 1, 0, 1000));
    CHECK(cookie_store(&j, "s=3; Secure; Path=/", "www.example.com", "/", 1, 0, 1000));
    CHECK(cookie_store(&j, "e=4; Path=/; Expires=Thu, 01-Jan-1970 00:20:00 GMT", "www.example.com", "/", 1, 0, 1000));
    CHECK(!cookie_store(&j, "h=9", "www.example.com", "/a/b", 1, 1, 1000)); CHECK(!cookie_store(&j, "s=9; Secure", "www.example.com", "/", 0, 0, 1000));
    cookie_header(&j, "www.example.com", "/a/c", 1, 0, 1000, &o); CHECK(!strcmp(strbuf_cstr(&o), "h=2; d=1; s=3; e=4"));
    strbuf_truncate(&o, 0); cookie_header(&j, "other.example.com", "/a/c", 0, 0, 1000, &o); CHECK(!strcmp(strbuf_cstr(&o), "d=1"));
    strbuf_truncate(&o, 0); cookie_header(&j, "www.example.com", "/ab", 1, 1, 1300, &o); CHECK(!strcmp(strbuf_cstr(&o), "d=1; s=3"));
    strbuf_free(&o); cookie_jar_free(&j);
}
void t_after_head(void) {
    page *p = open_page("<head></head>\n<script language=javascript>\nvar n=0; function hit(x){n=x}\n</script>\n<style>p{color:red}</style><title>T</title>\n<table><tr><td><a id=a href=\"javascript:hit(12)\"><img name=rc11 width=20 height=20></a></table>", 0); CHECK(p != 0); if (!p) return;
    char out[200]; CHECK(page_eval(p, "document.body.innerHTML.indexOf('function')+' '+document.body.innerHTML.indexOf('color:red')+' '+document.title+' '+typeof hit+' '+document.getElementsByTagName('head')[0].getElementsByTagName('script').length", out, sizeof out) && !strcmp(out, "-1 -1 T function 1"));
    canvas cv; CHECK(rd_canvas_init(&cv, 200, 100)); page_render(p, &cv, 0, 0); rd_canvas_free(&cv);
    double r[4]; CHECK(page_eval(p, "var i=document.images['rc11']; i.offsetWidth", out, sizeof out) && !strcmp(out, "20"));
    CHECK(page_eval(p, "document.getElementById('a').click(); 1", out, sizeof out)); CHECK(page_eval(p, "n", out, sizeof out) && !strcmp(out, "12"));
    (void)r; char link[200] = ""; for (int y = 0; y < 100 && !link[0]; y += 4) for (int x = 0; x < 200 && !link[0]; x += 4) page_link_at(p, x, y, link, sizeof link); CHECK(!strcmp(link, "javascript:hit(12)"));
    page_close(p); font_shutdown();
}
void t_nul_script(void) {
    static const char html[] = "<script>var t=\"ab\0cd\".split(\"\0\"); document.write(\"<p id=r>\"+t.length+t[1]+\"</p>\")</script>";
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); CHECK(p != 0); if (!p) return; CHECK(page_set_html(p, "about:blank", html, sizeof html - 1));
    char out[64]; CHECK(page_eval(p, "document.getElementById('r').innerHTML", out, sizeof out) && !strcmp(out, "2cd")); page_close(p); font_shutdown();
}
void t_dom_ifaces(void) {
    page *p = open_page("<body><div id=d></div><input id=i>", 0); char out[64];
    CHECK(page_eval(p, "Element.prototype.A=function(t){var e=this.ownerDocument.createElement(t);this.appendChild(e);return e}; document.getElementById('d').A('span').tagName", out, sizeof out) && !strcmp(out, "SPAN"));
    CHECK(page_eval(p, "var d=document.getElementById('d'), i=document.getElementById('i'); [d instanceof HTMLDivElement, d instanceof HTMLElement, d instanceof Node, i instanceof HTMLInputElement, i instanceof HTMLDivElement, document instanceof HTMLDocument, Node.TEXT_NODE, d.ELEMENT_NODE].join()", out, sizeof out) && !strcmp(out, "true,true,true,true,false,true,3,1"));
    CHECK(page_eval(p, "var f=document.createElement('form'); f.innerHTML='<input name=face value=7><input name=action value=a>'; document.body.appendChild(f); f.face.value+f.action.value+f.method", out, sizeof out) && !strncmp(out, "7a", 2));
    page_close(p); font_shutdown();
}
void t_img_events(void) {
    page *p = open_page("<body><script>var log=''; var a=new Image(); a.src='data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw=='; a.onload=function(){log+='L'+a.width+a.complete}; var b=new Image(); b.onerror=function(){log+='E'+b.complete}; b.src='data:image/png;base64,AAAA'; log+='S'</script>", 0);
    char out[64]; page_tick(p, 10); CHECK(page_eval(p, "log", out, sizeof out) && !strcmp(out, "SL1trueEtrue"));
    page_close(p); font_shutdown();
}
void t_hit_layers(void) {
    static const char html[] = "<body style='margin:0'><div style='float:left'><input id=q style='width:200px'></div><div id=u style='text-align:right;line-height:40px'><a href=#>x</a></div>";
    page_opts o; memset(&o, 0, sizeof o); o.js = 1; page *p = page_open(&o); CHECK(p != 0); if (!p) return; CHECK(page_set_html(p, "http://example.invalid/", html, sizeof html - 1));
    CHECK(page_layout(p, 800, 600)); page_pointer(p, 0, 50, 10); page_pointer(p, 1, 50, 10); page_pointer(p, 2, 50, 10);
    char out[64]; CHECK(page_eval(p, "document.activeElement.id", out, sizeof out) && !strcmp(out, "q"));
    page_key(p, 0, 'a', 0, 1); CHECK(page_eval(p, "document.getElementById('q').value", out, sizeof out) && !strcmp(out, "a"));
    CHECK(page_eval(p, "document.body.innerHTML='<form name=f action=/such><input name=s value=1></form><a id=b href=#>Suchen</a>'; var b=document.getElementById('b'); b.onclick=function(){document.f.submit()}; b.click(); 1", out, sizeof out));
    { const char *pu = page_pending_url(p, 0); CHECK(pu && strstr(pu, "such?s=1")); }
    page_close(p); font_shutdown();
}
void t_dyn_script(void) {
    page *p = open_page("<body><div id=d></div><script>var log=''; var s=document.createElement('script'); s.text='log+=1'; document.body.appendChild(s); log+=2; document.body.appendChild(s); var t=document.createElement('script'); t.onload=function(){log+='L'}; document.body.appendChild(t); t.src='data:text/javascript,log%2B%3D3'; document.getElementById('d').innerHTML='<script>log+=9<\\/script>'</script>", 0);
    char out[64]; page_tick(p, 10); CHECK(page_eval(p, "log", out, sizeof out) && !strcmp(out, "123L")); page_close(p); font_shutdown();
}
void t_suggest_apis(void) {
    page *p = open_page("<body><input id=q><table><tbody id=b></tbody></table><ul class=l><li>1</li><li class=x>2</li></ul><script>var n=0; document.getElementById('q').addEventListener('input', function(){n++}, false); document.getElementById('b').innerHTML='<tr class=r><td class=c>a</td></tr>'; var o=''; [].forEach.call(document.querySelectorAll('ul.l > li, td.c'), function(e){o+=e.innerHTML}); o+=document.querySelector('.r').querySelector('.c').innerHTML; o+=' x '.trim()+document.getElementsByTagName('table').length+[3,4].indexOf(4)</script>", 0);
    char out[64]; CHECK(page_eval(p, "o", out, sizeof out) && !strcmp(out, "a12ax11")); page_close(p); font_shutdown();
}
void t_comments(void) {
    static const char *const c[] = { "<!------->", "<!-------->", "<!-->", "<!--->", "<!---->", "<!-- a --!>", "<!-- x -- y -->", "<!--a-b--c--->" };
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        char doc[128], out[64]; snprintf(doc, sizeof doc, "<body>%s<b>x</b><!-- e -->", c[i]);
        page *p = open_page(doc, 0); CHECK(page_eval(p, "document.getElementsByTagName('b').length", out, sizeof out) && !strcmp(out, "1")); page_close(p);
    }
    page *p = open_page("<body><div id=d><!--a-b--></div>", 0); char out[64]; CHECK(page_eval(p, "document.getElementById('d').firstChild.data", out, sizeof out) && !strcmp(out, "a-b")); page_close(p); font_shutdown();
}
void t_hover_menu(void) {
    page *p = open_page("<style>.m{position:relative;z-index:9}.menu{position:absolute;top:1em;left:0;visibility:hidden;background:#eee;margin:0;padding:0;width:100px}.m:hover .menu{visibility:visible}.menu a{display:block;height:20px}"
        "#under{position:relative;height:200px}#under span{display:block;height:200px}</style><body style='margin:0'><div><span class=m><a id=b href='#'>Menu</a><div class=menu><a id=i1 href='/1'>eins</a><a id=i2 href='/2'>two</a></div></span></div><div id=under><span>Text darunter</span></div><script>var x</script>", 0);
    double r[4]; uint32_t i2 = 0; char out[64];
    canvas cv; rd_canvas_init(&cv, 300, 200); page_render(p, &cv, 0, 0);
    page_pointer(p, 0, 10, 8); CHECK(page_needs_paint(p));
    CHECK(page_hit_test(p, 10, 45) != 0 && page_needs_paint(p));
    page_pointer(p, 0, 10, 45); i2 = page_hit_test(p, 10, 45);
    CHECK(page_node_rect(p, i2, r) && r[2] == 100 && r[3] == 20);
    CHECK(page_eval(p, "var q=document.getElementById('i2').getBoundingClientRect(); getComputedStyle(document.getElementById('i2'),null).visibility+' '+q.top", out, sizeof out) && !strncmp(out, "visible ", 8));
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_select_popup(void) {
    page *p = open_page("<body style='margin:0'><select onchange=\"window.c=this.selectedIndex\"><option>a<option selected label=Be>b<option disabled>c<option>d</select><script>var c=-1</script>", 0);
    canvas cv; rd_canvas_init(&cv, 300, 200); page_render(p, &cv, 0, 0);
    uint32_t n = 0; int rc[4], cur = -1; page *q = page_select_at(p, 5, 5, &n, rc); CHECK(q == p && rc[2] > 10 && rc[3] > 10);
    char b[32]; CHECK(q && page_select_info(p, q, n, &cur) == 4 && cur == 1);
    CHECK(q && page_select_label(q, n, 1, b, sizeof b) == 1 && !strcmp(b, "Be") && page_select_label(q, n, 2, b, sizeof b) == -1 && !page_select_label(q, n, 9, b, sizeof b));
    if (q) page_select_pick(q, n, 3);
    char out[32]; CHECK(page_eval(p, "c+' '+document.getElementsByTagName('select')[0].value", out, sizeof out) && !strcmp(out, "3 d"));
    CHECK(!page_select_at(p, 250, 150, &n, rc));
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_editing(void) {
    page *p = open_page("<body style='margin:0'><input id=a maxlength=8 value=abc><textarea id=t cols=10 rows=3></textarea><p id=x>one two</p><p>three</p><script>var n=0; document.getElementById('a').oninput=function(){n++}</script>", 0);
    canvas cv; rd_canvas_init(&cv, 400, 300); page_render(p, &cv, 0, 0);
    char out[64]; double r[4];
#define KEY(code, ch, mods) page_key(p, code, ch, mods, 1)
#define VAL(e, want) CHECK(page_eval(p, e, out, sizeof out) && !strcmp(out, want))
    page_eval(p, "document.getElementById('a').focus()", out, sizeof out);
    KEY(36, 0, 0); KEY(0, 'X', 0); VAL("document.getElementById('a').value", "Xabc");
    KEY(39, 0, 1); KEY(39, 0, 1); KEY(0, 'Y', 0); VAL("document.getElementById('a').value+' '+n", "XYc 2");
    KEY(46, 0, 0); KEY(8, 0, 0); VAL("document.getElementById('a').value", "X");
    for (int i = 0; i < 12; i++) KEY(0, 'm', 0); VAL("document.getElementById('a').value.length", "8");
    KEY(65, 0, 2); char *s = page_selected_text(p, 1); CHECK(s && !strcmp(s, "Xmmmmmmm")); free(s); VAL("document.getElementById('a').value", "");
    page_eval(p, "document.getElementById('t').focus()", out, sizeof out);
    for (const char *c = "aa bb"; *c; c++) KEY(0, *c, 0); KEY(13, 0, 0); KEY(0, 'z', 0); KEY(38, 0, 0); KEY(36, 0, 0); KEY(35, 0, 1);
    s = page_selected_text(p, 0); CHECK(s && !strcmp(s, "aa bb")); free(s);
    page_eval(p, "document.getElementById('t').blur(); var q=document.getElementById('x').getBoundingClientRect(); q.left+' '+(q.top+5)", out, sizeof out);
    CHECK(page_node_rect(p, page_hit_test(p, 0, 0), r));
    int y = (int)atof(strchr(out, ' ') + 1);
    page_render(p, &cv, 0, 0); page_pointer(p, 1, 0, y); page_pointer(p, 0, 390, y + 40); page_pointer(p, 2, 390, y + 40);
    s = page_selected_text(p, 0); CHECK(s && !strcmp(s, "one two\nthree")); free(s);
    page_pointer(p, 1, 5, y); page_pointer(p, 2, 5, y); CHECK(!page_selected_text(p, 0));
    page_select_all(p); s = page_selected_text(p, 0); CHECK(s && strstr(s, "three")); free(s);
#undef KEY
#undef VAL
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_scrollbox(void) {
    page *p = open_page("<body style='margin:0'><div id=b style='height:50px;width:100px;overflow:auto'><div id=i style='height:40px'>a</div><div id=j style='height:100px'>b</div></div><div id=u style='height:200px'>u</div><script>var x</script>", 0);
    char out[96]; canvas cv; rd_canvas_init(&cv, 300, 200); page_render(p, &cv, 0, 0);
#define VAL(e, want) CHECK(page_eval(p, e, out, sizeof out) && !strcmp(out, want))
    VAL("var b=document.getElementById('b'), i=document.getElementById('i'); b.scrollHeight+' '+b.scrollTop+' '+b.offsetHeight", "140 0 50");
    VAL("b.scrollTop=30; b.scrollTop+' '+i.getBoundingClientRect().top", "30 -30");
    VAL("b.scrollTop=1000; b.scrollTop+''", "90");
    page_wheel(p, 10, 10, 0, -40); VAL("b.scrollTop+''", "50");
    page_wheel(p, 10, 10, 0, -400); VAL("b.scrollTop+''", "0");
    page_wheel(p, 10, 10, 0, 40); page_mark_dirty(p); VAL("b.scrollTop+' '+i.getBoundingClientRect().top", "40 -40");
    page_render(p, &cv, 0, 0); uint32_t h = page_hit_test(p, 10, 100); double r[4]; CHECK(page_node_rect(p, h, r) && r[3] == 200);
#undef VAL
    rd_canvas_free(&cv); page_close(p); font_shutdown();
}
void t_listbox_file(void) {
    FILE *f = fopen("build/upload.txt", "wb"); if (f) { fputs("HALLO-DATEI", f); fclose(f); }
    page *p = open_page("<body style='margin:0'><form id=f method=post enctype='multipart/form-data' action='x'><select id=l name=l multiple size=4 style='display:block'><option>a<option>b<option>c<option>d<option>e<option>f</select><input type=file name=up id=u style='display:block'></form><script>var n=0; document.getElementById('l').onchange=function(){n++}; function sel(){var o=document.getElementById('l').options, r=''; for(var i=0;i<o.length;i++) if(o[i].selected) r+=o[i].text; return r+' '+n}</script>", 0);
    char out[96]; canvas cv; rd_canvas_init(&cv, 300, 200); page_render(p, &cv, 0, 0); double r[4]; page_eval(p, "var q=document.getElementById('l').getBoundingClientRect(); q.height+''", out, sizeof out); int h = atoi(out), rh = (h - 2) / 4;
#define VAL(e, want) CHECK(page_eval(p, e, out, sizeof out) && !strcmp(out, want))
#define CLICK(row, m) page_set_modifiers(p, m), page_pointer(p, 1, 5, 2 + (row) * rh + rh / 2), page_pointer(p, 2, 5, 2 + (row) * rh + rh / 2)
    CLICK(1, 0); VAL("sel()", "b 1"); CLICK(3, 1); VAL("sel()", "bcd 2"); CLICK(2, 2); VAL("sel()", "bd 3"); CLICK(0, 0); VAL("sel()", "a 4");
    page_wheel(p, 5, 5, 0, 40); CLICK(0, 0); VAL("sel()", "c 5");
    VAL("var u=document.getElementById('u'); u.value='/etc/passwd'; u.value", "");
    uint32_t node = 0; page_eval(p, "var w=document.getElementById('u').getBoundingClientRect(); w.top+''", out, sizeof out);
    page *pg = page_file_at(p, 10, atoi(out) + 5, &node); CHECK(pg == p && node); if (pg) page_file_set(pg, node, "build/upload.txt");
    VAL("u.value", "C:\\fakepath\\upload.txt");
    page_eval(p, "document.getElementById('f').submit()", out, sizeof out); const char *body = 0;
    CHECK(page_pending_url(p, &body) && body && strstr(body, "filename=\"upload.txt\"") && strstr(body, "HALLO-DATEI") && strstr(body, "text/plain"));
    VAL("u.value=''; u.value", "");
    (void)r;
#undef VAL
#undef CLICK
    rd_canvas_free(&cv); page_close(p); font_shutdown(); remove("build/upload.txt");
}
void t_xml_popup(void) {
    page *p = open_page("<body><script>var d=new DOMParser().parseFromString('<?xml version=\"1.0\"?><!-- k --><list n=\"2\"><Item id=\"a&amp;b\"><name>One &lt;1&gt;</name></Item> <Item id=\"c\"><name><![CDATA[<two>]]></name></Item></list>', 'text/xml'), it=d.getElementsByTagName('Item')</script>", 0);
    char out[128];
    CHECK(page_eval(p, "d.documentElement.getAttribute('n')+' '+it.length+' '+it[0].getAttribute('id')+' '+it[0].getElementsByTagName('name')[0].firstChild.nodeValue+' '+it[1].firstChild.firstChild.nodeValue", out, sizeof out) && !strcmp(out, "2 2 a&b One <1> <two>"));
    CHECK(page_eval(p, "(function(){ var seen=0, keep={v:7}; var el=document.createElement('input'); el.type='button'; document.body.appendChild(el); Promise.resolve().then(function(){}); new MutationObserver(function(){seen++}).observe(document.body,{attributes:true}); document.body.setAttribute('data-k','1'); el.onclick=function(){ var a=[1,2,3]; return a.join() }; el.click(); el.focus(); el.dispatchEvent(new Event('x')); return keep.v + ':' + el.tagName; })()", out, sizeof out) && !strcmp(out, "7:INPUT"));
    CHECK(page_eval(p, "new DOMParser().parseFromString('<a><b></a>', 'text/xml').documentElement.nodeName", out, sizeof out) && !strcasecmp(out, "parsererror"));
    CHECK(page_eval(p, "var w=window.open('', 'pop'); w.focus(); w.document.write('x'); w.close(); w.closed+''", out, sizeof out) && !strcmp(out, "true"));
    page_close(p); font_shutdown();
}
void t_media(void) {
    page *p = open_page("<body style='margin:0'><video id=v controls><source src='x.mp4' type='video/mp4'><object><p>Fallback for old browsers</p></object></video><audio id=a src=y.ogg></audio><p>danach</p><script>var v=document.getElementById('v'), a=document.getElementById('a'), n=new Audio('z.mp3')</script>", 0);
    char out[128]; canvas cv; rd_canvas_init(&cv, 400, 300); page_render(p, &cv, 0, 0);
#define VAL(e, want) CHECK(page_eval(p, e, out, sizeof out) && !strcmp(out, want))
    VAL("v.paused+' '+v.currentTime+' '+v.readyState+' '+isNaN(v.duration)+' '+v.videoWidth", "true 0 0 true 0");
    VAL("v.play(); a.play(); n.play(); v.paused+' '+a.paused", "true true");
    VAL("v.volume=0.5; v.muted=true; v.loop=true; v.currentTime=3; v.volume+' '+v.muted+' '+v.loop+' '+v.currentTime", "0.5 true true 0");
    VAL("v.getBoundingClientRect().width+'x'+v.getBoundingClientRect().height", "300x150");
    VAL("typeof v.canPlayType('text/plain')+v.canPlayType('text/plain').length", "string0");
    page_pointer(p, 1, 15, 140); page_pointer(p, 2, 15, 140); page_tick(p, 100); VAL("v.paused+''", "true");
    int16_t buf[64]; CHECK(page_media_audio(p, buf, 32) == 0);
#undef VAL
    rd_canvas_free(&cv); page_close(p); font_shutdown();
    static const uint8_t junk[512] = { 0x1a, 0x45, 0xdf, 0xa3, 1, 2, 3 }; CHECK(media_open(junk, sizeof junk) == 0); CHECK(media_open(junk, 0) == 0);
    static const char pl[] = "#EXTM3U\n#EXTINF:1,\nfile:///etc/passwd\n"; CHECK(media_open((const uint8_t *)pl, sizeof pl - 1) == 0);
}
void t_media_wav(void) {
    static uint8_t wav[44 + 16000]; memcpy(wav, "RIFF", 4); memcpy(wav + 8, "WAVEfmt ", 8); memcpy(wav + 36, "data", 4);
    uint32_t v[] = { 36 + 16000, 16, 0x00010001, 8000, 16000, 0x00100002, 16000 }; int at[] = { 4, 16, 20, 24, 28, 32, 40 };
    for (int i = 0; i < 7; i++) for (int k = 0; k < 4; k++) wav[at[i] + k] = (uint8_t)(v[i] >> (8 * k));
    for (int i = 0; i < 8000; i++) { int16_t s = (i / 8) & 1 ? 8000 : -8000; wav[44 + 2 * i] = (uint8_t)s; wav[45 + 2 * i] = (uint8_t)((uint16_t)s >> 8); }
    media *m = media_open(wav, sizeof wav); if (!m) return;
    int w, h, hv, ha; double dur; media_info(m, &w, &h, &dur, &hv, &ha); CHECK(!hv && ha && dur > 0.9 && dur < 1.1);
    static int16_t out[2 * 4800]; CHECK(media_audio(m, out, 4800) == 4800); int loud = 0; for (int i = 0; i < 9600; i++) if (out[i] > 3000 || out[i] < -3000) loud++; CHECK(loud > 8000);
    media_audio_seek(m, 0.9); int got = media_audio(m, out, 4800) + media_audio(m, out, 4800); CHECK(got > 0 && got <= 9600); media_close(m);
    FILE *f = fopen("build/t.wav", "wb"); if (f) { fwrite(wav, 1, sizeof wav, f); fclose(f); }
    f = fopen("build/wav.html", "wb"); if (f) { fputs("<body><audio id=a controls src=t.wav></audio><script>var a=document.getElementById('a'), log=''; a.onplay=function(){log+='p'}; a.onended=function(){log+='e'}</script>", f); fclose(f); }
    page_opts o; memset(&o, 0, sizeof o); o.images = 1; o.js = 1; o.js_ops_limit = 2000000;
    page *p = page_open(&o); CHECK(p && page_load(p, "build/wav.html")); if (!p) return; canvas cv; rd_canvas_init(&cv, 400, 200); page_render(p, &cv, 0, 0); char r[32];
    CHECK(page_eval(p, "a.play(); a.paused+''", r, sizeof r) && !strcmp(r, "false")); CHECK(page_media_audio(p, out, 1024) == 1024); CHECK(out[100] != 0);
    for (int i = 0; i < 15; i++) page_tick(p, 100); CHECK(page_eval(p, "log+a.ended+a.paused", r, sizeof r) && !strcmp(r, "petruetrue"));
    rd_canvas_free(&cv); page_close(p); font_shutdown(); remove("build/t.wav"); remove("build/wav.html");
}
void t_css_quoted_url(void) {
    static const uint8_t bmp[] = { 'B','M', 58,0,0,0, 0,0,0,0, 54,0,0,0, 40,0,0,0, 1,0,0,0, 1,0,0,0, 1,0, 24,0, 0,0,0,0, 4,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,255,0 };
    FILE *f = fopen("build/q.bmp", "wb"); if (f) { fwrite(bmp, 1, sizeof bmp, f); fclose(f); }
    f = fopen("build/q.html", "wb"); if (f) { fputs("<style>body{margin:0} div{height:10px;width:10px} #a{background-image:url(\"q.bmp\")} #b{background-image:url( 'q.bmp' )}</style><div id=a></div><div id=b></div>", f); fclose(f); }
    page_opts o; memset(&o, 0, sizeof o); o.images = 1;
    page *p = page_open(&o); CHECK(p && page_load(p, "build/q.html")); if (!p) return; canvas cv; rd_canvas_init(&cv, 20, 30); page_render(p, &cv, 0, 0);
    CHECK((cv.px[5 * 20 + 5] & 0xffffff) == 0xff0000); CHECK((cv.px[15 * 20 + 5] & 0xffffff) == 0xff0000);
    rd_canvas_free(&cv); page_close(p); font_shutdown(); remove("build/q.bmp"); remove("build/q.html");
}

void t_html5_parser(void) {
    page *p = open_page("<!DOCTYPE html><body><template id=t><tr><td>a</td></tr></template><svg id=s viewbox='0 0 1 1'><foreignobject><p>x</p></foreignobject><title>T</title></svg>"
        "<p id=a><b><i>1</b>2</i><table><tr><td>z</td></tr>foster</table><select id=sel><div><option>o</option></div></select>"
        "<script>document.write('<em id=w>w');</script>ende</em>", 0);
    CHECK(p != 0); if (!p) return;
    EV("document.compatMode+' '+document.getElementById('t').childNodes.length", "CSS1Compat 0");
    EV("var t=document.getElementById('t'); t.content.childNodes.length+' '+t.content.firstChild.tagName+' '+t.innerHTML", "1 TR <tr><td>a</td></tr>");
    EV("var s=document.getElementById('s'); [s.tagName, s.namespaceURI, s.getAttribute('viewBox'), s.firstChild.tagName, s.firstChild.firstChild.tagName]+''",
       "svg,http://www.w3.org/2000/svg,0 0 1 1,foreignObject,P");
    EV("document.getElementById('a').innerHTML", "<b><i>1</i></b><i>2</i>");
    EV("document.getElementsByTagName('table')[0].previousSibling.nodeValue", "foster");
    EV("document.getElementById('sel').innerHTML", "<div><option>o</option></div>");
    EV("document.getElementById('w').textContent", "wende");
    EV("s.innerHTML='<lineargradient/><path/>'; [s.childNodes.length, s.firstChild.tagName, s.firstChild.namespaceURI.indexOf('svg')>0]+''", "2,linearGradient,true");
    EV("var c=t.cloneNode(true); c.content.childNodes.length", "1");
    EV("var m=document.createElementNS('http://www.w3.org/2000/svg','clipPath'); m.tagName+' '+m.localName", "clipPath clipPath");
    page_close(p);
}

void t_html5_dom(void) {
    for (g_stress = 0; g_stress < 2; g_stress++) {
    page *p = open_page("<!DOCTYPE html><style>#h{width:5px}</style><body><div id=a class=' x y x ' data-foo-bar=1><p class=q id=p>t</p></div><ul id=u></ul><select id=s><option>1</option></select>"
        "<script>var log=[]; document.addEventListener('DOMContentLoaded',function(e){log.push('dcl:'+e.type)}); window.onload=function(){log.push('load')};"
        "window.onpopstate=function(e){log.push('pop:'+JSON.stringify(e.state)+':'+location.pathname)}; window.addEventListener('hashchange',function(e){log.push('hash:'+location.hash)});</script>", 0);
    CHECK(p != 0); if (!p) return;
    EV("log.join()", "dcl:DOMContentLoaded,load");
    EV("var a=document.getElementById('a'), c=a.classList; [c.length,c[0],c[1],c.contains('y'),c.item(5)]+''", "2,x,y,true,");
    EV("c.add('z','x'); c.remove('y'); [a.className, c.toggle('z'), c.toggle('w'), c.toggle('w',true), c.replace('x','k'), a.className]+''", "x z,false,true,true,true,k w");
    EV("[a.dataset.fooBar, a.dataset.nix, 'fooBar' in a.dataset]+''", "1,,true");
    EV("a.dataset.aB=2; delete a.dataset.fooBar; [a.getAttribute('data-a-b'), a.hasAttribute('data-foo-bar')]+''", "2,false");
    EV("var q=document.getElementById('p'); [q.matches('div > p.q'), q.matches('ul p'), q.closest('div').id, q.closest('#p')===q, q.closest('ul')]+''", "true,false,a,true,");
    EV("var r=''; try{q.matches('>>')}catch(e){r='f'} r", "f");
    EV("var u=document.getElementById('u'); u.append('b', document.createElement('li')); u.prepend('a'); [u.childNodes.length, u.firstChild.nodeValue, u.childElementCount]+''", "3,a,1");
    EV("u.lastChild.before('c'); u.lastChild.after('d'); u.firstChild.replaceWith('e','f'); u.textContent", "efbcd");
    EV("u.innerHTML=''; u.insertAdjacentHTML('beforeend','<li>2</li>'); u.insertAdjacentHTML('afterbegin','<li>1</li>'); u.firstElementChild.textContent+u.lastElementChild.textContent+u.firstElementChild.nextElementSibling.textContent", "122");
    EV("u.insertAdjacentText('beforebegin','v'); u.previousSibling.nodeValue", "v");
    EV("u.firstChild.remove(); document.getElementById('s').remove(); [u.childElementCount, document.getElementById('s')]+''", "1,");
    EV("var l=document.getElementsByClassName('q'); var n=l.length; q.className='q r'; n+' '+l.length+' '+document.getElementsByClassName('r q').length", "1 1 1");
    EV("localStorage.setItem('k','v'); localStorage.n=5; [localStorage.getItem('k'), localStorage['n'], localStorage.length, localStorage.key(0), sessionStorage.length, localStorage.getItem('x')]+''", "v,5,2,k,0,");
    EV("localStorage.removeItem('k'); delete localStorage.n; localStorage.length", "0");
    EV("sessionStorage.x='1'; sessionStorage.clear(); sessionStorage.length", "0");
    EV("var h=history.length; history.pushState({a:1},'','two'); [location.pathname, history.length-h, history.state.a]+''", "/dir/two,1,1");
    EV("history.replaceState({a:2},''); [location.pathname, history.state.a]+''", "/dir/two,2");
    EV("var r=''; try{history.pushState(0,'','http://other.test/')}catch(e){r='f'} r", "f");
    EV("history.pushState(null,'','three'); log=[]; 1", "1");
    CHECK(page_history(p, -1)); EV("log.join()", "pop:{\"a\":2}:/dir/two");
    EV("log=[]; location.hash='s'; 1", "1"); page_follow(p); EV("log.join()", "hash:#s");
    EV("[matchMedia('(min-width: 100px)').matches, matchMedia('(max-width:10px)').matches, matchMedia('print').matches, matchMedia('screen and (orientation: landscape), print').matches]+''", "true,false,false,true");
    EV("var e=new CustomEvent('hi',{detail:7,bubbles:true}), got; document.addEventListener('hi',function(ev){got=ev.detail+':'+(ev instanceof Event)}); a.dispatchEvent(e); got", "7:true");
    EV("var t=0; requestAnimationFrame(function(x){t=x}); cancelAnimationFrame(requestAnimationFrame(function(){t=-1})); typeof performance.now()", "number");
    page_tick(p, 100); EV("t>0", "true");
    page_close(p);
    }
    g_stress = 0;
}

void t_css3(void) {
    page *p = open_page("<!DOCTYPE html><style>"
        "html{font-size:20px} body{margin:0} div{width:100px;height:10px}"
        "#bs{box-sizing:border-box;padding:10px;border:5px solid;height:40px;max-width:90px}"
        "#col{color:rgba(255,0,0,.5);background:hsl(120,100%,50%);border-top-color:#0000ff80}"
        "@media (min-width:100px) and (max-width:2000px){#mq{width:33px}} @media (max-width:100px){#mq{width:1px}} @media not screen{#mq{width:2px}}"
        "ul li{width:1px} li:nth-child(2n+1){width:2px} li:nth-last-child(1){height:3px} li:nth-of-type(2){height:4px} li:last-of-type{min-width:5px}"
        "#a~span{width:7px} p:not(.x){width:8px} p:not(.x, #never):first-of-type{height:9px} [data-k^=ab]{width:11px} [data-k$='yz']{height:12px} [data-k*=mm]{min-width:13px}"
        "em:empty{width:14px} input:checked{width:15px} input:disabled{height:16px} :root{min-height:17px} i:only-child{width:18px}"
        "#u{width:2rem;height:10vw;min-width:1vmin} q:nth-child( odd ){width:19px}"
        "</style><body><div id=bs></div><div id=col></div><div id=mq></div><ul><li id=l1></li><li id=l2></li><li id=l3></li></ul>"
        "<div><b id=a></b><i id=i0></i><span id=sp style=display:block></span></div><div><p class=x id=p1></p><p id=p2></p></div>"
        "<div id=at data-k=abmmyz></div><em id=em style=display:block></em><input type=checkbox checked disabled id=cb style='display:block;border:0;padding:0;margin:0'>"
        "<div><i id=oc style=display:block></i></div><div id=u></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function r(id){var e=document.getElementById(id);return e.offsetWidth+'x'+e.offsetHeight} r('bs')", "90x40");
    EV("var s=getComputedStyle(document.getElementById('col')); r('mq')", "33x10");
    EV("[r('l1'), r('l2'), r('l3')]+''", "2x0,1x4,5x3");
    EV("[r('sp'), r('p1'), r('p2')]+''", "7x0,100x0,8x0");
    EV("r('at')+' '+r('em')+' '+r('cb')+' '+r('oc')", "13x12 14x0 15x16 18x0");
    EV("r('u')", "40x80");
    EV("[document.querySelectorAll('li:nth-child(odd)').length, document.querySelectorAll('li:not(:first-child)').length, document.querySelector('[data-k$=yz]').id, document.documentElement.matches(':root')]+''", "2,2,at,true");
    page_close(p);
}

void t_shadow(void) {
    page *p = open_page("<!DOCTYPE html><style>p{color:#010000} my-x{margin:0}</style><body>"
        "<div id=d><template shadowrootmode=open><style>:host{display:block} p{color:#020000} ::slotted(b){color:#030000}</style><p id=sp>s</p><slot></slot></template><b id=lb>b</b></div>"
        "<my-x id=mx><span slot=t id=tt>T</span>rest</my-x><p id=out>o</p>"
        "<script>var seen=[];customElements.define('my-x',class extends HTMLElement{constructor(){super();var r=this.attachShadow({mode:'open'});"
        "r.innerHTML='<style>:host{display:block} .h{height:30px}</style><div class=h><slot name=t></slot></div><slot></slot><button id=bt>k</button>';}});"
        "var mx=document.getElementById('mx'),r=mx.shadowRoot;mx.addEventListener('click',function(e){seen.push(e.target.id+':'+e.composedPath().length)});mx.addEventListener('y',function(){seen.push('y')});</script>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function c(e){return getComputedStyle(e).color.replace(/[^0-9,]/g,'').split(',')[0]}[c(d=document.getElementById('d').shadowRoot.getElementById('sp')),c(document.getElementById('lb')),c(document.getElementById('out'))]+''", "2,3,1");
    EV("[r.querySelector('.h').offsetHeight, document.querySelector('.h'), r.host===mx, mx.innerHTML.indexOf('class'), r.querySelector('#bt').getRootNode()===r, r.querySelector('#bt').isConnected, document.getElementById('tt').assignedSlot.name]+''", "30,,true,-1,true,true,t");
    EV("var b=r.querySelector('#bt');b.click();b.dispatchEvent(new CustomEvent('y',{bubbles:true}));b.dispatchEvent(new CustomEvent('y',{bubbles:true,composed:true}));seen.join()", "mx:5,y");
    page_close(p);
}

void t_paint_effects(void) {
    page *p = open_page("<!DOCTYPE html><style>body{margin:0;font:10px/12px monospace} div{position:absolute;width:40px;height:40px;background:#f00}"
        "#a{left:0;top:0;border-radius:50%} #b{left:60px;top:0;background:#00f;box-shadow:10px 0 0 #000} #c{left:130px;top:0;opacity:.5} #d{left:190px;top:0;outline:3px solid #0f0}"
        "#e{left:240px;top:0;clip-path:inset(0 0 50% 0)} #f{left:0;top:60px;overflow:hidden;border-radius:20px;background:none} #f b{display:block;height:40px;background:#f00}"
        "#g{left:60px;top:60px;box-shadow:var(--s);--s:0 0 8px 2px #000;border:2px solid #0f0;border-radius:10px}"
        "#h{left:0;top:120px;height:auto;width:100px;overflow:hidden;line-clamp:2;-webkit-line-clamp:2;background:none} #i{left:150px;top:120px;width:60px;height:12px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;background:none}</style>"
        "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f><b></b></div><div id=g></div><div id=h>aa<br>bb<br>cc<br>dd</div><div id=i>abcdefghijklmnop</div>", 0);
    CHECK(p != 0); if (!p) return;
    canvas cv; CHECK(rd_canvas_init(&cv, 300, 200)); page_render(p, &cv, 0, 0);
#undef PX
#define PX(x, y) (cv.px[(y) * 300 + (x)] & 0xffffff)
    CHECK(PX(1, 1) == 0xffffff); CHECK(PX(20, 20) == 0xff0000);
    CHECK(PX(105, 20) == 0x000000); CHECK(PX(80, 20) == 0x0000ff);
    CHECK(PX(150, 20) >> 16 == 0xff); CHECK((PX(150, 20) & 255) > 110 && (PX(150, 20) & 255) < 145);
    CHECK(PX(188, 20) == 0x00ff00);
    CHECK(PX(260, 5) == 0xff0000); CHECK(PX(260, 30) == 0xffffff);
    CHECK(PX(1, 61) == 0xffffff); CHECK(PX(20, 80) == 0xff0000);
    CHECK((PX(58, 80) & 255) > 20 && (PX(58, 80) & 255) < 250); CHECK(PX(80, 61) == 0x00ff00);
#undef PX
    rd_canvas_free(&cv);
    EV("document.getElementById('h').offsetHeight+''", "24");
    page_close(p);
    p = open_page("<!DOCTYPE html><body style=margin:0><style>.g{display:grid;--m:100px;grid-template-columns:[full-start] 1fr [content-start] minmax(0,var(--m)) [content-end] 1fr [full-end];width:400px}.g>*{grid-column:content}.g>.w{grid-column:full}.g>.h{grid-column-end:full-end}</style>"
        "<div class=g id=g><div id=a>a</div><div class=w id=b>b</div><div class=h id=c>c</div><div id=d style='grid-area:full'>d</div></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function r(i){var e=document.getElementById(i);return e.offsetLeft+':'+e.offsetWidth}[r('a'),r('b'),r('c'),r('d'),getComputedStyle(document.getElementById('g')).display]+''", "150:100,0:400,150:250,0:400,grid");
    page_close(p);
    p = open_page("<!DOCTYPE html><body style=margin:0><div style='width:200px;text-align:justify;font:10px/12px monospace'>aa bb cc <a id=l>dd</a> eeeeeeeeeeeeeeeeeeeeeeeeeeee</div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var l=document.getElementById('l');[Math.round(l.offsetLeft+l.offsetWidth), l.offsetWidth<20]+''", "200,true");
    page_close(p);
    p = open_page("<!DOCTYPE html><body style=margin:0><div style='float:left;width:50px;height:100px'></div><br clear=all><div id=c>x</div>"
        "<div id=f style='float:left'><video width=250 height=100 style='display:block;max-width:100%;height:auto'></video></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("[document.getElementById('c').offsetTop, document.getElementById('f').offsetWidth]+''", "100,250");
    page_close(p);
    p = open_page("<!DOCTYPE html><style>#a{color:#010000;font-family:system-ui} @media print{#a{color:#090000}} @media screen{#a{width:30px}} @media print{.z,#a{font-family:serif}}</style><div id=a>x</div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("var s=getComputedStyle(document.getElementById('a'));[s.color.replace(/[^0-9,]/g,'').split(',')[0],s.fontFamily,s.width]+''", "1,sans-serif,30px");
    page_close(p);
    p = open_page("<!DOCTYPE html><body style='margin:0;font:10px/10px monospace'><style>a{display:inline-flex;position:relative}a::after{content:'';position:absolute;left:0;bottom:0;width:100%;height:2px}#b::before{content:'xxxx';position:absolute}#c{text-align:center}#c i{display:block;text-align:start}</style>"
        "<div><a id=a><span id=s>Article</span></a></div><div id=b>y</div><div id=c><i id=i>z</i></div>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function w(i){return document.getElementById(i).offsetWidth}[w('a')===w('s'), document.getElementById('b').offsetHeight, getComputedStyle(document.getElementById('i')).textAlign]+''", "true,10,left");
    EV("var a='';for(var i=0;i<300;i++)a+='x';var b=a+'B',c=a+'C',d=b+'D';[a.length,b.slice(-2),c.slice(-2),d.slice(-3),a===a.slice(0),b!==c,typeof d].join()", "300,xB,xC,xBD,true,true,string");
    EV("var keep=[],m=new Map(),s='';for(var i=0;i<20000;i++){s+=String.fromCharCode(97+i%26);if(i%997===0)keep.push(s);if(i%3000===0){var junk=[];for(var j=0;j<3000;j++)junk.push({j:j,t:'q'+j})}}m.set(s,1);var o={};o[s]=2;[s.length,keep.length,keep[20].length,keep[20].slice(-3),m.get(s.slice(0)),o[s.slice(0)],s.charCodeAt(19999)].join()", "20000,21,19941,wxy,1,2,102");
    EV("(function(){var s=0,i;for(i=0;i<1000;i++){s=(s+i*7)%1000003;if(i%2&&!(i>500))s^=i<<3}return s+','+i})()", "520075,1000");
    EV("(function(){var x=0,n=NaN,z=-0,k=0;while(k<200){if(n<1||n>=1||n==n)x+=1;if(n!=n)x+=1000;z*=1;k++}return x+','+(1/z)+','+(4294967297|0)+','+(1e300|0)})()", "200000,-Infinity,1,0");
    EV("(function(){var s='',t=0;for(var i=0;i<300;i++){t+=1;if(i===100)s='x'}var u=0;for(var j=0;j<300;j++){u=u+s.length}return t+','+u})()", "300,300");
    EV("eval('var q=0;for(var i=0;i<500;i++)q=i*2')+','+(function(){var o={v:0};for(var i=0;i<200;i++)o.v+=i;return o.v})()", "998,19900");
    EV("var cv=document.createElement('canvas'),g=cv.getContext('2d');[cv.width,cv.height,g.canvas===cv,g.fillStyle,cv.getContext('webgl'),cv.getContext('2d')===g].join()", "300,150,true,#000000,,true");
    EV("g.fillStyle='rgba(255,0,0,0.5)';cv.width=20;cv.height=20;[g.fillStyle,g.getImageData(0,0,1,1).data[3]].join()", "#000000,0");
    EV("g.fillStyle='#f00';g.fillRect(0,0,10,10);g.fillStyle='#00f';g.beginPath();g.arc(15,15,5,0,7);g.fill();var px=function(x,y){return Array.prototype.join.call(g.getImageData(x,y,1,1).data,' ')};[px(5,5),px(15,15),px(10,0),px(19,10)].join()", "255 0 0 255,0 0 255 255,0 0 0 0,0 0 0 0");
    EV("g.reset();var l=g.createLinearGradient(0,0,20,0);l.addColorStop(0,'#000');l.addColorStop(1,'#fff');g.fillStyle=l;g.fillRect(0,0,20,20);g.save();g.fillStyle='green';g.restore();[px(0,0),px(19,0),g.fillStyle===l].join()", "6 6 6 255,249 249 249 255,true");
    EV("g.reset();g.beginPath();g.rect(0,0,10,20);g.clip();g.fillRect(0,0,20,20);[px(9,9),px(10,9)].join()", "0 0 0 255,0 0 0 0");
    EV("g.reset();g.translate(10,10);g.rotate(Math.PI/2);g.fillRect(0,0,5,5);[px(7,12),px(12,12),g.isPointInPath(1,1)].join()", "0 0 0 255,0 0 0 0,false");
    EV("g.reset();g.lineWidth=4;g.beginPath();g.moveTo(0,10);g.lineTo(20,10);g.stroke();g.globalCompositeOperation='destination-out';g.fillRect(0,0,5,20);[px(10,9),px(10,13),px(2,9)].join()", "0 0 0 255,0 0 0 0,0 0 0 0");
    EV("g.reset();var d=g.createImageData(2,2);d.data[0]=9;d.data[3]=255;g.putImageData(d,3,3);[d instanceof ImageData,d.data.length,px(3,3),new ImageData(4,2).data.length,cv.toDataURL().indexOf('data:image/png;base64,iVBORw0KGgo'),g.measureText('mm').width>10].join()", "true,16,9 0 0 255,32,0,true");
    EV("g.reset();g.fill(new Path2D('M2 2 H18 V18 H2 Z M6 6 v8 h8 v-8 z'),'evenodd');[px(3,3),px(10,10),g.isPointInPath(new Path2D('M0 0L20 0L0 20z'),3,3)].join()", "0 0 0 255,0 0 0 0,true");
    EV("[typeof 1n, 2n**70n, 123456789012345678901234567890n*3n/7n, -7n/2n, -7n>>1n, ~5n, -5n^3n, 1n<<70n].join()", "bigint,1180591620717411303424,52910052433862433814814814810,-3,-4,-6,-8,1180591620717411303424");
    EV("[5n==5, 5n===5, 5n<6, '10'>9n, 3n>2.5, 0n||7n, 10n**30n===10n**30n, BigInt.asIntN(8,255n), BigInt('0xff'), Number(2n**53n), (255n).toString(2)].join()", "true,false,true,true,true,7,true,-1,255,9007199254740992,11111111");
    EV("var r=[];[function(){1n+1},function(){+1n},function(){1n/0n},function(){JSON.stringify(1n)},function(){BigInt(1.5)},function(){new BigInt(1)}].forEach(function(f){try{f();r.push('-')}catch(e){r.push(e.name)}});r.join()", "TypeError,TypeError,RangeError,TypeError,RangeError,TypeError");
    EV("[matchMedia('(max-width: calc(100000px - 1px))').matches, matchMedia('(min-width: calc(1px + 1px))').matches, matchMedia('(max-width: calc(2px - 1px))').matches]+''", "true,true,false");
    page_close(p); font_shutdown();
}

void t_css_modern(void) {
    page *p = open_page("<!DOCTYPE html><style>"
        "@layer base, top; @layer top { #l1{color:#010000} #l2{color:#020000} } @layer base { #l1.x{color:#090000} } #l2{color:#030000}"
        "@layer base { #l3{color:#040000 !important} } @layer top { #l3{color:#050000 !important} }"
        "@supports (display:flex) and (not (no-such-prop:1)) { #s1{color:#010000} } @supports (no-such-prop:1) or selector(:has(a)) { #s2{color:#020000} } @supports not (display:block) { #s2{color:#090000} }"
        ":is(div, #nix) #i1{color:#010000} :where(#i2){color:#090000} p#i2{color:#020000} #i3:not(.a, .b){color:#030000}"
        "div:has(> p.mark) #h1{color:#010000} div:has(+ em) #h2{color:#020000} body:has(.nirgends) #h1{color:#090000}"
        "#n{color:#010000; & span{color:#020000} &.k{width:5px} .k &{height:6px} @media (min-width:1px){ margin-left:7px }}"
        "@media (width >= 100px) and (hover: hover){#m{color:#010000}} @media (400px < width <= 500px){#m{color:#090000}}"
        "a:is(:not(.z), .y):is(.w):not(.q):where(a[href]){color:#070000}"
        "</style><body><p id=l1 class=x></p><p id=l2></p><p id=l3></p><p id=s1></p><p id=s2></p><div><p id=i1></p></div><p id=i2></p><p id=i3 class=c></p>"
        "<div><p class=mark></p><p id=h1></p></div><div><p id=h2></p></div><em></em><div id=n class=k><span id=ns></span></div><p id=m></p><a id=a1 href=x class=w>a</a><a id=a2 class=w>b</a>", 0);
    CHECK(p != 0); if (!p) return;
    EV("function c(i){return getComputedStyle(document.getElementById(i)).color.replace(/[^0-9,]/g,'').split(',')[0]}['l1','l2','l3'].map(c)+''", "1,3,4");
    EV("['s1','s2','i1','i2','i3','h1','h2'].map(c)+''", "1,2,1,2,3,1,2");
    EV("['n','ns','m','a1'].map(c).join()+' '+getComputedStyle(document.getElementById('n')).width+' '+getComputedStyle(document.getElementById('n')).marginLeft", "1,2,1,7 5px 7px");
    EV("c('a2')==='7'", "false");
    EV("var t=document.createElement('p');document.body.appendChild(t);['oklch(62.8% 0.2577 29.23)','color-mix(in srgb, red 50%, blue)','light-dark(#010203, red)','hwb(0 0% 0%)','rgb(255 0 0 / 50%)'].map(function(v){t.style.color='';t.style.color=v;return getComputedStyle(t).color}).join(';')",
       "rgb(255, 0, 0);rgb(128, 0, 128);rgb(1, 2, 3);rgb(255, 0, 0);rgba(255, 0, 0, 0.5)");
    EV("typeof Promise.withResolvers().resolve+' '+[...new Set([1,2]).union(new Set([3]))]+' '+[1,2,3].values().map(x=>x*2).filter(x=>x>2).toArray()", "function 1,2,3 4,6");
    page_close(p);
}
