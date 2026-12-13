#include "../embed/page.h"
#include "../layout/ldump.h"
#include "../core/mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void mem_line(const char *line) { fprintf(stderr, "%s\n", line); }
static void print_rect(void *ctx, uint32_t idx, uint32_t node, const char *tag, double x, double y, double w, double h) { (void)ctx; (void)node; printf("%u %s %.2f %.2f %.2f %.2f\n", idx, tag, x, y, w, h); }
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: render in.html out.png|--dump [w] [h] [--full] [--noimg] [--nojs] [--wait ms]\n"); return 2; }
    int wait_ms = 0, dumpmode = !strcmp(argv[2], "--dump"), full = 0, w = 800, h = 600, ai = 0; page_opts po; memset(&po, 0, sizeof po); po.images = 1; po.js = 1; po.user_agent = "Parallax-render";
    for (int i = 3; i < argc; i++) { if (!strcmp(argv[i], "--full")) full = 1; else if (!strcmp(argv[i], "--noimg")) po.images = 0; else if (!strcmp(argv[i], "--nojs")) po.js = 0; else if (!strcmp(argv[i], "--wait") && i + 1 < argc) wait_ms = atoi(argv[++i]); else { int v = atoi(argv[i]); if (ai == 0) w = v; else h = v; ai++; } }
    page *p = page_open(&po); if (p) page_set_viewport(p, w, h);
    if (!p || !page_load(p, argv[1])) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
    for (int t = 0; t < wait_ms; t += 20) { page_tick(p, 20); if (page_pending_url(p, 0)) page_follow(p); }
    if (!page_layout(p, w, h)) { fprintf(stderr, "layout failed\n"); return 1; }
    if (!dumpmode && getenv("PARALLAX_BENCH")) {
        canvas cv; if (!rd_canvas_init(&cv, w, h)) return 1; canvas strip = { cv.px, w, 40 };
        clock_t t0 = clock(); for (int i = 0; i < 100; i++) page_render(p, &cv, 0, 400); clock_t t1 = clock();
        for (int i = 0; i < 100; i++) page_render(p, &strip, 0, 400 + h - 40);
        fprintf(stderr, "paint full %.2f ms, strip %.2f ms\n", (double)(t1 - t0) * 10 / CLOCKS_PER_SEC, (double)(clock() - t1) * 10 / CLOCKS_PER_SEC);
    }
    if (dumpmode) lb_element_rects(page_layout_ptr(p), print_rect, 0);
    else {
        int ph = full ? page_doc_height(p) : h; if (ph < 1) ph = 1; if (ph > 30000) ph = 30000;
        canvas cv; if (!rd_canvas_init(&cv, w, ph)) return 1; int sx, sy; page_scroll(p, &sx, &sy); page_render(p, &cv, sx, full ? 0 : sy); rd_write_png(&cv, argv[2]); rd_canvas_free(&cv);
    }
    if (getenv("PARALLAX_MEM")) mem_report_csv(mem_line);
    page_close(p); return 0;
}
