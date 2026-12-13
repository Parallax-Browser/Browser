#include "../embed/page.h"
#include "../web/jsdom.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t rs;
static uint32_t rnd(uint32_t n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)((rs >> 11) % n); }
static const char *obj[] = { "document.body", "document.documentElement", "a", "b", "c", "document.forms[0]", "document.forms[0].elements[0]", "document.getElementsByTagName('*')[%u]", "document.getElementById('t')", "document.getElementById('s')", "document", "a.firstChild", "b.parentNode", "c.lastChild" };
static const char *stmt[] = {
    "a=%s;", "b=%s;", "c=%s;", "%s.appendChild(%s);", "%s.insertBefore(%s,%s);", "%s.removeChild(%s);", "%s.replaceChild(%s,%s);", "a=%s.cloneNode(true);",
    "%s.innerHTML='<p onclick=\"a=1\">x<b>y</b></p><table><tr><td>z</table>';", "%s.innerHTML=%s.innerHTML;", "%s.outerHTML='<i>o</i>';", "%s.textContent='abc';",
    "a=document.createElement('div');", "b=document.createTextNode('txt');", "c=document.createDocumentFragment();", "%s.setAttribute('style','float:left;width:50%%');", "%s.style.position='absolute';",
    "%s.style.display='table-cell';", "%s.className='k';", "x=%s.offsetWidth+%s.offsetTop;", "x=getComputedStyle(%s,null).width;", "%s.value='v';", "%s.checked=true;", "%s.selectedIndex=3;",
    "%s.click();", "%s.focus();", "%s.onclick=function(){%s.removeChild(%s)};", "%s.addEventListener('click',function(){a.innerHTML=''},true);", "%s.submit();", "%s.reset();",
    "%s.add(new Option('n','m'));", "%s.remove(0);", "%s.insertRow(0).insertCell(0);", "%s.deleteRow(0);", "x=%s.rows.length;", "x=%s.getElementsByTagName('td').length;", "%s.normalize();",
    "setTimeout(function(){%s.appendChild(%s)},1);", "document.write('<p>w</p>');", "document.title='z';", "document.open();document.write('<b>n</b>');document.close();",
    "%s.setAttribute('onfocus','this.blur()');", "%s.options.length=1;", "x=String(%s)+%s.nodeName+%s.childNodes.length;", "%s.scrollIntoView();", "x=%s.getBoundingClientRect().left;" };
int main(int argc, char **argv) {
    long n = argc > 1 ? atol(argv[1]) : 200; rs = argc > 2 ? strtoull(argv[2], 0, 10) | 1 : 12345;
    const char *html = "<body><div id=d><p>one<p id=t>two</div><form action=x><input name=i><input type=checkbox><input type=radio name=r><select id=s><option>a<option>b</select><input type=submit><input type=reset></form><table><tr><td>1</table><a href=#d>l</a><img usemap=#m width=50 height=50 src=x><map name=m><area coords=1,2,30,40 href=#t></map><iframe></iframe></body>";
    for (long it = 0; it < n; it++) {
        if (it % 2) {
            static const char *frag[] = { "<div>", "</div>", "<p", ">", "<table><tr><td>", "</table>", "<!--", "-->", "<script>", "</scr'+'ipt>", "<scr'+'ipt>document.write(\\'<b>x\\')</scr'+'ipt>", "a='", "\\\"", "<frameset>", "<textarea>", "</body>", "</html>", "<plaintext>", "&am", "text" };
            static const char *stat[] = { "<p>", "</p>", "<b>", "-->", "v>", "'>", "</script>", "<i", " x=1>", "<form>", "</form>", "<head>", "<body>", "zz" };
            char doc[4096]; size_t k = 0; int parts = 1 + (int)rnd(12);
            for (int q = 0; q < parts && k < sizeof doc - 400; q++) { k += (size_t)snprintf(doc + k, sizeof doc - k, "<script>document.write('%s')%s</script>", frag[rnd(20)], rnd(4) ? "" : ";document.body&&document.body.offsetWidth"); k += (size_t)snprintf(doc + k, sizeof doc - k, "%s", stat[rnd(14)]); }
            page_opts so; memset(&so, 0, sizeof so); so.js = 1; so.js_ops_limit = 100000; page *sp = page_open(&so); page_set_html(sp, "http://f.test/s.html", doc, (uint32_t)k);
            canvas sc; if (rd_canvas_init(&sc, 100, 80)) { page_render(sp, &sc, 0, 0); rd_canvas_free(&sc); } page_close(sp);
        }
        page_opts o; memset(&o, 0, sizeof o); o.js = 1; o.js_ops_limit = 100000;
        page *p = page_open(&o); page_set_html(p, "http://f.test/p.html", html, (uint32_t)strlen(html));
        page_eval(p, "var a=document.body,b=document.body,c=document.body,x;", 0, 0);
        if (rnd(4) == 0) domjs_stress(p);
        int ns = 5 + (int)rnd(40);
        for (int s = 0; s < ns; s++) {
            const char *f = stmt[rnd(sizeof stmt / sizeof *stmt)]; char code[1024]; size_t k = 0;
            for (const char *q = f; *q && k < sizeof code - 120; q++) {
                if (q[0] == '%' && q[1] == 's') { char t[96]; snprintf(t, sizeof t, obj[rnd(sizeof obj / sizeof *obj)], rnd(30)); k += (size_t)snprintf(code + k, sizeof code - k, "%s", t); q++; }
                else if (q[0] == '%' && q[1] == '%') { code[k++] = '%'; q++; } else code[k++] = *q;
            }
            code[k] = 0; page_eval(p, code, 0, 0);
            if (rnd(6) == 0) page_tick(p, 5);
            if (rnd(8) == 0) page_click(p, (int)rnd(800), (int)rnd(300));
            if (rnd(5) == 0) page_pointer(p, (int)rnd(3), (int)rnd(800), (int)rnd(300));
            if (rnd(5) == 0) { static const int k[] = { 8, 9, 13, 32, 38, 40, 65, 0 }; int c = k[rnd(8)]; page_key(p, c, c == 9 || c == 38 || c == 40 ? 0 : c ? c : (int)rnd(0x3000) + 32, (int)rnd(2), (int)rnd(2)); }
            if (rnd(10) == 0) { page_set_scroll(p, 0, (int)rnd(500)); page_follow(p); }
        }
        canvas cv; if (rd_canvas_init(&cv, 200, 150)) { page_render(p, &cv, 0, 0); rd_canvas_free(&cv); }
        page_close(p);
    }
    printf("dom-fuzz: %ld runs without crash\n", n); return 0;
}
