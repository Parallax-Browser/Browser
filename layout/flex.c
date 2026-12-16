#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "lint.h"
#include "../core/mem.h"
#include "../style/cssvalues.h"

static lu max0(lu v) { return v > 0 ? v : 0; }
static int is_grid(const cstyle *c) { return c->display == D_GRID || c->display == D_INLINE_GRID; }
static int is_container(const cstyle *c) { return c->display == D_FLEX || c->display == D_INLINE_FLEX || is_grid(c); }

typedef struct {
    uint32_t id; const cstyle *c;
    int32_t order, seq;
    lu base, hyp, main, min, max;
    lu bpm, bpc;
    lu ms, me, cs, ce;
    lu w, h;
    uint8_t ams, ame, acs, ace, frozen, align;
    int r, col, rs, cspan;
} item;

static void layout_item(layout *L, uint32_t id, lu w, lu sh) {
    lbox *b = lb_box(L, id);
    if (b->lw == w && b->lsh == sh) { b->w = w; b->h = b->lh; return; }
    b->spec_h = sh;
    if (b->type == BT_TABLE) { lu tw, th; lb_layout_table(L, id, w + b->bl + b->br + b->pl + b->pr, &tw, &th, 0); b = lb_box(L, id); b->w = tw; b->h = sh >= 0 && sh > th ? sh : th; }
    else if (b->type == BT_REPLACED) {
        lu rw, rh; lb_replaced_size(L, id, w, &rw, &rh); b = lb_box(L, id); b->w = w; b->h = sh >= 0 ? sh : rw > 0 ? (lu)((int64_t)rh * w / rw) : rh; b->base = LU_MIN;
    } else {
        lb_layout_block_bfc(L, id, w, w, 0); b = lb_box(L, id);
        if (sh >= 0) b->h = sh;
        else { const cstyle *c = cs_style(L->s, b->style); if (c->aspect && c->height.t == LT_AUTO) { lu ah = (lu)((int64_t)(b->w + (c->box_sizing ? b->bl + b->br + b->pl + b->pr : 0)) * 1000 / c->aspect) - (c->box_sizing ? b->bt + b->bb + b->pt + b->pb : 0); if (ah > b->h) b->h = ah; } }
    }
    b->lw = w; b->lsh = sh; b->lh = b->h;
}
static int height_matters(layout *L, uint32_t id) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    if (is_container(c)) return 1;
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) { const cstyle *kc = cs_style(L->s, lb_box(L, k)->style); if (kc->height.t == LT_PCT) return 1; }
    return b->abs_first != 0;
}
static void set_height(layout *L, item *it, lu h) {
    lbox *b = lb_box(L, it->id);
    if (h != b->h && height_matters(L, it->id)) layout_item(L, it->id, it->w, h); else { b->spec_h = h; b->h = h; }
    it->h = h;
}
static lu len_of(const clen *l, lu base, lu bp, int border_box) {
    lu v;
    if (l->t == LT_PX) v = l->v; else if (l->t == LT_PCT) { if (base < 0) return -1; v = (lu)((int64_t)base * l->v / 6400) + l->add; } else return -1;
    return border_box ? max0(v - bp) : max0(v);
}

static int cmp_item(const void *a, const void *b) { const item *x = a, *y = b; return x->order != y->order ? (x->order < y->order ? -1 : 1) : (x->seq < y->seq ? -1 : 1); }
static uint32_t collect(layout *L, uint32_t id, lu cbw, vec *items) {
    int sorted = 0;
    for (uint32_t k = lb_box(L, id)->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k);
        if (kb->type == BT_ABSPOS_ANCHOR) { kb->x = 0; kb->y = 0; continue; }
        if (kb->flags & BF_ABS) continue;
        if (kb->type == BT_TEXT || kb->type == BT_MARKER || kb->type == BT_BR) continue;
        item *it = vec_push(items, sizeof(item)); if (!it) break; memset(it, 0, sizeof *it);
        lb_resolve_box(L, kb, cbw);
        it->id = k; it->c = cs_style(L->s, kb->style); it->order = it->c->order; it->seq = (int32_t)items->len; if (it->order) sorted = 1;
    }
    if (sorted) qsort(items->data, items->len, sizeof(item), cmp_item);
    return items->len;
}

static int align_of(const cstyle *box, const cstyle *kid) { int a = kid->align_self ? kid->align_self : box->align_items; return a ? a : AL_STRETCH; }
static void distribute(int how, lu freesp, int n, lu *lead, lu *between) {
    *lead = 0; *between = 0;
    if (how == AL_END) *lead = freesp;
    else if (how == AL_CENTER) *lead = freesp / 2;
    else if (how == AL_BETWEEN) { if (freesp > 0 && n > 1) *between = freesp / (n - 1); }
    else if (how == AL_AROUND) { if (freesp > 0 && n > 0) { *between = freesp / n; *lead = *between / 2; } else *lead = freesp / 2; }
    else if (how == AL_EVENLY) { if (freesp > 0) { *between = freesp / (n + 1); *lead = *between; } else *lead = freesp / 2; }
}
static void place(layout *L, item *it, lu cw, lu x, lu y) {
    lbox *b = lb_box(L, it->id); b->x = x; b->y = y; b->mb_out = 0;
    lb_rel_offset(L, b, cw, lb_box(L, b->parent)->spec_h);
    if (b->abs_first) lb_do_abs(L, it->id);
}

static void flex_measure(layout *L, item *it, const cstyle *bc, int column, lu cw, lu ch) {
    lbox *b = lb_box(L, it->id); const cstyle *c = it->c; int bb = c->box_sizing;
    lu hbp = b->bl + b->br + b->pl + b->pr, vbp = b->bt + b->bb + b->pt + b->pb;
    it->align = (uint8_t)align_of(bc, c);
    if (!column) {
        it->bpm = hbp; it->bpc = vbp; it->ms = b->ml; it->me = b->mr; it->cs = b->mt; it->ce = b->mb;
        it->ams = c->margin[3].t == LT_AUTO; it->ame = c->margin[1].t == LT_AUTO; it->acs = c->margin[0].t == LT_AUTO; it->ace = c->margin[2].t == LT_AUTO;
        lu spec = len_of(&c->width, cw, hbp, bb), basis = c->flex_basis.t == LT_AUTO ? -1 : len_of(&c->flex_basis, cw, hbp, bb);
        lu mn = -1, mx = -1;
        if (b->type == BT_REPLACED) { lu rw, rh; lu dh = len_of(&c->height, ch, vbp, bb); b->spec_h = dh; lb_replaced_size(L, it->id, cw, &rw, &rh); mn = mx = rw; }
        if (basis >= 0) it->base = basis; else if (spec >= 0) it->base = spec; else { if (mx < 0) lb_intrinsic(L, it->id, &mn, &mx); it->base = mx; }
        it->max = c->max_w.t == LT_NONE ? -1 : len_of(&c->max_w, cw, hbp, bb);
        if (c->min_w.t != LT_AUTO) it->min = max0(len_of(&c->min_w, cw, hbp, bb));
        else if (c->overflow != OV_VISIBLE) it->min = 0;
        else { if (mn < 0) lb_intrinsic(L, it->id, &mn, &mx); it->min = spec >= 0 && spec < mn ? spec : mn; if (it->max >= 0 && it->min > it->max) it->min = it->max; }
    } else {
        it->bpm = vbp; it->bpc = hbp; it->ms = b->mt; it->me = b->mb; it->cs = b->ml; it->ce = b->mr;
        it->ams = c->margin[0].t == LT_AUTO; it->ame = c->margin[2].t == LT_AUTO; it->acs = c->margin[3].t == LT_AUTO; it->ace = c->margin[1].t == LT_AUTO;
        lu w = len_of(&c->width, cw, hbp, bb), avail = max0(cw - hbp - it->cs - it->ce);
        if (w < 0) {
            if (it->align == AL_STRETCH && !it->acs && !it->ace && b->type != BT_REPLACED) w = avail;
            else if (b->type == BT_REPLACED) { lu rh; lb_replaced_size(L, it->id, cw, &w, &rh); }
            else { lu mn, mx; lb_intrinsic(L, it->id, &mn, &mx); w = mx < avail ? mx : (mn > avail ? mn : avail); }
        }
        { lu maxw = c->max_w.t == LT_NONE ? -1 : len_of(&c->max_w, cw, hbp, bb), minw = len_of(&c->min_w, cw, hbp, bb); if (maxw >= 0 && w > maxw) w = maxw; if (minw > 0 && w < minw) w = minw; }
        it->w = w;
        lu spec = len_of(&c->height, ch, vbp, bb), basis = c->flex_basis.t == LT_AUTO ? -1 : len_of(&c->flex_basis, ch, vbp, bb);
        lu nat = -1;
        it->max = c->max_h.t == LT_NONE ? -1 : len_of(&c->max_h, ch, vbp, bb);
        if (basis < 0 || (c->min_h.t == LT_AUTO && c->overflow == OV_VISIBLE)) { layout_item(L, it->id, w, -1); b = lb_box(L, it->id); nat = b->h; }
        it->base = basis >= 0 ? basis : spec >= 0 ? spec : nat;
        if (c->min_h.t != LT_AUTO) it->min = max0(len_of(&c->min_h, ch, vbp, bb));
        else if (c->overflow != OV_VISIBLE || nat < 0) it->min = 0;
        else { it->min = spec >= 0 && spec < nat ? spec : nat; if (it->max >= 0 && it->min > it->max) it->min = it->max; }
    }
    lu h = it->base; if (it->max >= 0 && h > it->max) h = it->max; if (h < it->min) h = it->min; it->hyp = max0(h);
}
static void flex_resolve(item *v, int n, lu avail, lu gap) {
    int64_t used = (int64_t)gap * (n - 1); for (int i = 0; i < n; i++) used += (int64_t)v[i].hyp + v[i].bpm + v[i].ms + v[i].me;
    int grow = used < avail; int64_t initial = 0;
    for (int i = 0; i < n; i++) {
        item *it = &v[i]; uint32_t f = grow ? it->c->flex_grow : it->c->flex_shrink;
        it->frozen = f == 0 || (grow ? it->base > it->hyp : it->base < it->hyp); it->main = it->frozen ? it->hyp : it->base;
    }
    initial = (int64_t)avail - (int64_t)gap * (n - 1); for (int i = 0; i < n; i++) initial -= (int64_t)(v[i].frozen ? v[i].main : v[i].base) + v[i].bpm + v[i].ms + v[i].me;
    for (int round = 0; round <= n; round++) {
        int64_t rem = (int64_t)avail - (int64_t)gap * (n - 1); double sum = 0, weighted = 0; int open = 0;
        for (int i = 0; i < n; i++) {
            item *it = &v[i]; rem -= (int64_t)(it->frozen ? it->main : it->base) + it->bpm + it->ms + it->me;
            if (!it->frozen) { open++; double f = (grow ? it->c->flex_grow : it->c->flex_shrink) / 100.0; sum += f; weighted += f * (grow ? 1 : (double)it->base); }
        }
        if (!open) break;
        if (sum < 1 && (double)initial * sum < (double)(rem < 0 ? -rem : rem)) rem = (int64_t)((double)initial * sum);
        if (grow ? rem < 0 : rem > 0) rem = 0;
        double violation = 0;
        for (int i = 0; i < n; i++) {
            item *it = &v[i]; if (it->frozen) continue;
            double f = (grow ? it->c->flex_grow : it->c->flex_shrink) / 100.0 * (grow ? 1 : (double)it->base);
            double t = it->base + (weighted > 0 ? (double)rem * f / weighted : 0), cl = t;
            if (it->max >= 0 && cl > it->max) cl = it->max; if (cl < it->min) cl = it->min; if (cl < 0) cl = 0;
            it->main = (lu)cl; it->hyp = (lu)t; violation += cl - t;
        }
        int any = 0;
        for (int i = 0; i < n; i++) {
            item *it = &v[i]; if (it->frozen) continue;
            if (violation > 0.5 ? it->main > it->hyp : violation < -0.5 ? it->main < it->hyp : 1) { it->frozen = 1; any = 1; }
        }
        if (!any) break;
    }
}
typedef struct { int from, n; lu cross; } fline;
static lu flex_layout(layout *L, uint32_t id) {
    lbox *box = lb_box(L, id); const cstyle *bc = cs_style(L->s, box->style);
    lu cw = box->w, ch = box->spec_h; int column = bc->flex_dir >= 2, reverse = bc->flex_dir & 1, wrap = bc->flex_wrap != 0;
    lu vbp = box->bt + box->bb + box->pt + box->pb;
    lu minh = len_of(&bc->min_h, -1, vbp, bc->box_sizing), maxh = bc->max_h.t == LT_NONE ? -1 : len_of(&bc->max_h, -1, vbp, bc->box_sizing);
    lu gap_main = max0(len_of(column ? &bc->row_gap : &bc->col_gap, column ? ch : cw, 0, 0)), gap_cross = max0(len_of(column ? &bc->col_gap : &bc->row_gap, column ? cw : ch, 0, 0));
    vec items; vec_init(&items, MEM_LAYOUT); vec lines; vec_init(&lines, MEM_LAYOUT);
    int n = (int)collect(L, id, cw, &items); item *v = (item *)items.data;
    lu content = 0;
    for (int i = 0; i < n; i++) flex_measure(L, &v[i], bc, column, cw, ch);
    lu avail = cw;
    if (column) {
        int64_t sum = n > 0 ? (int64_t)gap_main * (n - 1) : 0; for (int i = 0; i < n; i++) sum += (int64_t)v[i].hyp + v[i].bpm + v[i].ms + v[i].me;
        lu s = sum > 0x3fffffff ? 0x3fffffff : (lu)sum;
        if (ch >= 0) avail = ch; else { avail = s; if (minh > avail) avail = minh; if (maxh >= 0 && avail > maxh) avail = maxh; }
    }
    for (int i = 0; i < n;) {
        fline *ln = vec_push(&lines, sizeof(fline)); if (!ln) break; ln->from = i; ln->cross = 0; int64_t used = 0; int j = i;
        for (; j < n; j++) { int64_t o = (int64_t)v[j].hyp + v[j].bpm + v[j].ms + v[j].me + (j > i ? gap_main : 0); if (wrap && j > i && (!column || ch >= 0 || maxh >= 0) && used + o > avail) break; used += o; }
        ln->n = j - i; i = j;
        flex_resolve(v + ln->from, ln->n, avail, gap_main);
    }
    int nl = (int)lines.len; fline *lv = (fline *)lines.data;
    for (int l = 0; l < nl; l++) {
        for (int i = lv[l].from; i < lv[l].from + lv[l].n; i++) {
            item *it = &v[i];
            if (!column) {
                lu sh = len_of(&it->c->height, ch, it->bpc, it->c->box_sizing);
                it->w = it->main; layout_item(L, it->id, it->w, sh); it->h = lb_box(L, it->id)->h;
                if (sh < 0) { const cstyle *c = it->c; lu mx = c->max_h.t == LT_NONE ? -1 : len_of(&c->max_h, ch, it->bpc, c->box_sizing), mn = len_of(&c->min_h, ch, it->bpc, c->box_sizing); if (mx >= 0 && it->h > mx) it->h = mx; if (mn > 0 && it->h < mn) it->h = mn; lb_box(L, it->id)->h = it->h; }
            }
            lu o = (column ? it->w : it->h) + it->bpc + it->cs + it->ce; if (o > lv[l].cross) lv[l].cross = o;
        }
    }
    lu cross_def = column ? cw : ch >= 0 ? ch : -1;
    if (!column && ch < 0 && nl == 1) { if (minh > lv[0].cross) cross_def = minh; else if (maxh >= 0 && lv[0].cross > maxh) cross_def = maxh; }
    lu clead = 0, cbetween = 0;
    if (cross_def >= 0 && nl) {
        if (!wrap) lv[0].cross = cross_def;
        else {
            int64_t tot = (int64_t)gap_cross * (nl - 1); for (int l = 0; l < nl; l++) tot += lv[l].cross;
            lu rest = (lu)(cross_def - tot);
            if (bc->align_content == AL_NORMAL || bc->align_content == AL_STRETCH) { if (rest > 0) for (int l = 0; l < nl; l++) lv[l].cross += rest / nl; }
            else distribute(bc->align_content, rest, nl, &clead, &cbetween);
        }
    }
    lu cpos = clead;
    lu cross_total = 0;
    for (int l = 0; l < nl; l++) cross_total += lv[l].cross + (l ? gap_cross + cbetween : 0);
    cross_total += clead;
    if (cross_def > cross_total) cross_total = cross_def;
    for (int l = 0; l < nl; l++) {
        item *w = v + lv[l].from; int m = lv[l].n; lu line = lv[l].cross;
        int64_t used = (int64_t)gap_main * (m - 1); int autos = 0;
        for (int i = 0; i < m; i++) { used += (int64_t)w[i].main + w[i].bpm + w[i].ms + w[i].me; autos += w[i].ams + w[i].ame; }
        lu rest = (lu)(avail - used), lead = 0, between = 0;
        if (autos && rest > 0) { lu each = rest / autos; for (int i = 0; i < m; i++) { if (w[i].ams) w[i].ms += each; if (w[i].ame) w[i].me += each; } }
        else distribute(bc->justify_content == AL_STRETCH || bc->justify_content == AL_NORMAL ? AL_START : bc->justify_content, rest, m, &lead, &between);
        lu mpos = lead;
        for (int i = 0; i < m; i++) {
            item *it = &w[i];
            lu size = it->main + it->bpm;
            lu cfree = line - (column ? it->w : it->h) - it->bpc - it->cs - it->ce, coff = 0;
            if (it->acs && it->ace) coff = cfree > 0 ? cfree / 2 : 0;
            else if (it->acs) coff = max0(cfree);
            else if (it->ace) coff = 0;
            else if (it->align == AL_CENTER) coff = cfree / 2;
            else if (it->align == AL_END) coff = cfree;
            else if (it->align == AL_STRETCH && !column && it->c->height.t == LT_AUTO && lb_box(L, it->id)->type != BT_REPLACED && !it->c->aspect) {
                lu h = max0(line - it->bpc - it->cs - it->ce);
                lu mx = it->c->max_h.t == LT_NONE ? -1 : len_of(&it->c->max_h, ch, it->bpc, it->c->box_sizing), mn = len_of(&it->c->min_h, ch, it->bpc, it->c->box_sizing);
                if (mx >= 0 && h > mx) h = mx; if (mn > 0 && h < mn) h = mn;
                set_height(L, it, h);
            }
            if (column) { layout_item(L, it->id, it->w, -1); it->h = lb_box(L, it->id)->h; set_height(L, it, it->main); }
            lu mp = mpos + it->ms, cp = cpos + it->cs + coff;
            if (reverse) mp = avail - mp - size;
            if (bc->flex_wrap == 2) cp = cross_total - cp - ((column ? it->w : it->h) + it->bpc);
            lbox *b = lb_box(L, it->id); if (column) { b->mt = it->ms; b->mb = it->me; } else { b->ml = it->ms; b->mr = it->me; b->mt = it->cs; b->mb = it->ce; }
            place(L, it, cw, column ? cp : mp, column ? mp : cp);
            mpos += it->ms + size + it->me + gap_main + between;
        }
        if (column) { lu end = mpos - (m ? gap_main + between : 0); if (end > content) content = end; }
        cpos += line + gap_cross + cbetween;
    }
    if (column) { if (avail > content) content = avail; } else content = cross_total;
    vec_free(&items, sizeof(item)); vec_free(&lines, sizeof(fline));
    return content;
}

enum { TK_AUTO, TK_PX, TK_PCT, TK_FR, TK_MINC, TK_MAXC };
typedef struct { uint8_t mink, maxk, fit; int32_t minv, maxv; lu base, limit, pos; } track;
#define MAX_TRACKS 1000
typedef struct { const char *p; const cstyle *c; cs_calc_ctx cx; vec *out; int autorep, autofit; lu avail, gap; int depth; vec *lines; } tparse;
typedef struct { const char *name; uint32_t len; int line; } gline;

static void skip_ws(const char **p) { while (**p && (isspace((unsigned char)**p) || **p == ',')) (*p)++; }
static const char *fn_end(const char *p) { int d = 0; while (*p) { if (*p == '(') d++; else if (*p == ')') { if (--d <= 0) return p + 1; } p++; } return p; }
static int track_size(tparse *t, const char **pp, uint8_t *kind, int32_t *val) {
    const char *p = *pp;
    if (!strncasecmp(p, "min-content", 11)) { *kind = TK_MINC; *val = 0; *pp = p + 11; return 1; }
    if (!strncasecmp(p, "max-content", 11)) { *kind = TK_MAXC; *val = 0; *pp = p + 11; return 1; }
    if (!strncasecmp(p, "auto", 4)) { *kind = TK_AUTO; *val = 0; *pp = p + 4; return 1; }
    if (!strncasecmp(p, "calc(", 5) || !strncasecmp(p, "min(", 4) || !strncasecmp(p, "max(", 4) || !strncasecmp(p, "clamp(", 6)) {
        const char *e = fn_end(p); char buf[256]; size_t n = (size_t)(e - p); *pp = e; if (n >= sizeof buf) return 0; memcpy(buf, p, n); buf[n] = 0;
        double px = 0, pct = 0; if (!cs_calc_eval(buf, &t->cx, &px, &pct)) return 0;
        if (pct != 0) px += pct * t->avail / 6400.0;
        *kind = TK_PX; *val = (int32_t)(px * 64); return 1;
    }
    char *end; double v = strtod(p, &end); if (end == p) return 0;
    if (!strncasecmp(end, "fr", 2)) { *kind = TK_FR; *val = (int32_t)(v * 64); end += 2; }
    else if (*end == '%') { *kind = TK_PCT; *val = (int32_t)(v * 64); end++; }
    else {
        double f = 1; if (!strncasecmp(end, "px", 2)) { f = cs_zoom; end += 2; } else if (!strncasecmp(end, "rem", 3)) { f = t->cx.rem; end += 3; } else if (!strncasecmp(end, "em", 2)) { f = t->cx.fs; end += 2; }
        else if (!strncasecmp(end, "vw", 2)) { f = t->cx.vw / 100.0 * cs_zoom; end += 2; } else if (!strncasecmp(end, "vh", 2)) { f = t->cx.vh / 100.0 * cs_zoom; end += 2; } else if (!strncasecmp(end, "ch", 2)) { f = t->cx.fs / 2; end += 2; }
        else if (!strncasecmp(end, "pt", 2)) { f = 4.0 / 3 * cs_zoom; end += 2; }
        double px = v * f; if (px > 1e6) px = 1e6; if (px < 0) px = 0; *kind = TK_PX; *val = (int32_t)(px * 64);
    }
    *pp = end; return 1;
}
static void parse_tracks(tparse *t, const char **pp, int in_func);
static int one_track(tparse *t, const char **pp) {
    const char *p = *pp; track tr; memset(&tr, 0, sizeof tr);
    if (!strncasecmp(p, "minmax(", 7)) {
        p += 7; skip_ws(&p); if (!track_size(t, &p, &tr.mink, &tr.minv)) return 0; skip_ws(&p); if (!track_size(t, &p, &tr.maxk, &tr.maxv)) return 0; skip_ws(&p); if (*p == ')') p++;
    } else if (!strncasecmp(p, "fit-content(", 12)) {
        p += 12; skip_ws(&p); uint8_t k; if (!track_size(t, &p, &k, &tr.maxv)) return 0; if (k == TK_PCT) tr.maxv = (int32_t)((int64_t)t->avail * tr.maxv / 6400); tr.fit = 1; skip_ws(&p); if (*p == ')') p++;
    } else {
        uint8_t k; int32_t v; if (!track_size(t, &p, &k, &v)) return 0;
        tr.maxk = k; tr.maxv = v; if (k == TK_FR) { tr.mink = TK_AUTO; } else { tr.mink = k; tr.minv = v; }
    }
    *pp = p;
    if (t->out->len < MAX_TRACKS) { track *o = vec_push(t->out, sizeof(track)); if (o) *o = tr; }
    return 1;
}
static void parse_tracks(tparse *t, const char **pp, int in_func) {
    const char *p = *pp;
    while (*p) {
        skip_ws(&p);
        if (!*p) break;
        if (*p == ')') { if (in_func) p++; else { p++; continue; } break; }
        if (*p == '[') {
            p++;
            while (*p && *p != ']') { skip_ws(&p); const char *f = p; while (*p && *p != ']' && !isspace((unsigned char)*p)) p++; if (p > f && t->lines && t->lines->len < 512) { gline *g = vec_push(t->lines, sizeof(gline)); if (g) { g->name = f; g->len = (uint32_t)(p - f); g->line = (int)t->out->len; } } }
            if (*p) p++; continue;
        }
        if (!strncasecmp(p, "repeat(", 7) && t->depth < 3) {
            p += 7; skip_ws(&p); int count = 0, automode = 0;
            if (!strncasecmp(p, "auto-fill", 9)) { automode = 1; p += 9; } else if (!strncasecmp(p, "auto-fit", 8)) { automode = 2; p += 8; } else { char *e; long c = strtol(p, &e, 10); p = e; count = c < 0 ? 0 : c > MAX_TRACKS ? MAX_TRACKS : (int)c; }
            skip_ws(&p);
            uint32_t from = t->out->len; t->depth++; parse_tracks(t, &p, 1); t->depth--;
            uint32_t per = t->out->len - from;
            if (automode && per) {
                int64_t one = 0; for (uint32_t i = 0; i < per; i++) { const track *tr = (const track *)t->out->data + from + i; int32_t s = tr->mink == TK_PX ? tr->minv : tr->maxk == TK_PX ? tr->maxv : tr->mink == TK_PCT ? (int32_t)((int64_t)t->avail * tr->minv / 6400) : PX(100); one += s > 0 ? s : PX(1); }
                int64_t fit = (t->avail + t->gap) / (one + (int64_t)t->gap * per); count = fit < 1 ? 1 : fit > 200 ? 200 : (int)fit;
                t->autorep = (int)per; t->autofit = automode == 2;
            }
            for (int r = 1; r < count; r++) for (uint32_t i = 0; i < per && t->out->len < MAX_TRACKS; i++) { track tr = ((track *)t->out->data)[from + i]; track *o = vec_push(t->out, sizeof(track)); if (o) *o = tr; }
            if (!count && !automode) t->out->len = from;
            continue;
        }
        if (!one_track(t, &p)) { while (*p && !isspace((unsigned char)*p)) p++; }
    }
    *pp = p;
}

typedef struct { const char *name; uint32_t len; int r0, r1, c0, c1; } area;
static void parse_areas(const char *s, vec *out, int *rows, int *cols) {
    *rows = *cols = 0;
    while (*s) {
        while (*s && *s != '"' && *s != '\'') s++;
        if (!*s) break;
        char q = *s++; int col = 0;
        while (*s && *s != q) {
            if (isspace((unsigned char)*s)) { s++; continue; }
            const char *f = s; if (*s == '.') while (*s == '.') s++; else while (*s && *s != q && *s != '.' && !isspace((unsigned char)*s)) s++;
            if (*f != '.') {
                uint32_t len = (uint32_t)(s - f); area *a = 0;
                for (uint32_t i = 0; i < out->len; i++) { area *x = vec_at(out, sizeof(area), i); if (x->len == len && !memcmp(x->name, f, len)) { a = x; break; } }
                if (!a && out->len < 256 && (a = vec_push(out, sizeof(area)))) { a->name = f; a->len = len; a->r0 = *rows; a->r1 = *rows + 1; a->c0 = col; a->c1 = col + 1; }
                else if (a) { if (*rows + 1 > a->r1) a->r1 = *rows + 1; if (col + 1 > a->c1) a->c1 = col + 1; if (col < a->c0) a->c0 = col; }
            }
            col++;
        }
        if (*s) s++;
        if (col > *cols) *cols = col; (*rows)++;
    }
}
static int grid_line(const char *s, const vec *areas, const vec *lines, int explicit_n, int is_row, int is_end, int *out) {
    while (isspace((unsigned char)*s)) s++;
    if (!strncasecmp(s, "span", 4) && (isspace((unsigned char)s[4]) || !s[4])) { s += 4; while (isspace((unsigned char)*s)) s++; int n = atoi(s); *out = n > 0 && n < MAX_TRACKS ? n : 1; return 2; }
    if (isdigit((unsigned char)*s) || *s == '-' || *s == '+') {
        if (*s == '-' && !isdigit((unsigned char)s[1])) goto name;
        long n = strtol(s, 0, 10); if (!n) return 0; if (n > MAX_TRACKS) n = MAX_TRACKS; if (n < -MAX_TRACKS) n = -MAX_TRACKS;
        int line = n > 0 ? (int)n - 1 : explicit_n + 1 + (int)n; *out = line < 0 ? 0 : line; return 1;
    }
name:;
    size_t len = strcspn(s, " \t\n");
    for (int pass = 0; lines && pass < 2; pass++) {
        const char *suf = pass ? "" : is_end ? "-end" : "-start"; size_t sl = strlen(suf);
        for (uint32_t i = 0; i < lines->len; i++) { const gline *g = (const gline *)lines->data + i; if (g->len == len + sl && !memcmp(g->name, s, len) && !memcmp(g->name + len, suf, sl)) { *out = g->line; return 1; } }
    }
    for (uint32_t i = 0; i < areas->len; i++) {
        const area *a = (const area *)areas->data + i; size_t l = len, al = a->len;
        if ((l == al && !memcmp(s, a->name, al)) || (l == al + (is_end ? 4 : 6) && !memcmp(s, a->name, al) && !memcmp(s + al, is_end ? "-end" : "-start", l - al))) { *out = is_row ? (is_end ? a->r1 : a->r0) : (is_end ? a->c1 : a->c0); return 1; }
    }
    return 0;
}
static void grid_axis(const cs_set *s, uint32_t a, uint32_t b, const vec *areas, const vec *lines, int explicit_n, int is_row, int *start, int *span) {
    const char *sa = a ? cs_extra(s, a) : "", *sb = b ? cs_extra(s, b) : "";
    while (isspace((unsigned char)*sa)) sa++; while (isspace((unsigned char)*sb)) sb++;
    if (!*sb && (isalpha((unsigned char)*sa) || *sa == '_') && strncasecmp(sa, "span", 4) && strncasecmp(sa, "auto", 4)) sb = sa;
    int va = 0, vb = 0, ka = *sa ? grid_line(sa, areas, lines, explicit_n, is_row, 0, &va) : 0, kb = *sb ? grid_line(sb, areas, lines, explicit_n, is_row, 1, &vb) : 0;
    *start = -1; *span = 1;
    if (ka == 1) { *start = va; if (kb == 1) { if (vb > va) *span = vb - va; else if (vb < va) { *start = vb; *span = va - vb; } } else if (kb == 2) *span = vb; }
    else if (kb == 1) { if (ka == 2) *span = va; *start = vb - *span; if (*start < 0) *start = 0; }
    else if (ka == 2) *span = va; else if (kb == 2) *span = vb;
    if (*start >= MAX_TRACKS) *start = MAX_TRACKS - 1;
    if (*span > MAX_TRACKS - (*start < 0 ? 0 : *start)) *span = MAX_TRACKS - (*start < 0 ? 0 : *start);
}
typedef struct { vec bits; int nc; } occ;
static int occ_free(occ *o, int r, int c, int rs, int cs) {
    for (int y = r; y < r + rs; y++) for (int x = c; x < c + cs; x++) { uint32_t i = (uint32_t)(y * o->nc + x); if (i < o->bits.len && o->bits.data[i]) return 0; }
    return 1;
}
static void occ_set(occ *o, int r, int c, int rs, int cs) {
    uint32_t need = (uint32_t)((r + rs) * o->nc); if (need > 200000) return;
    while (o->bits.len < need) { uint8_t *p = vec_push(&o->bits, 1); if (!p) return; *p = 0; }
    for (int y = r; y < r + rs; y++) for (int x = c; x < c + cs; x++) ((uint8_t *)o->bits.data)[y * o->nc + x] = 1;
}
static void size_tracks(track *t, int n, lu avail, lu gap, int stretch) {
    if (n <= 0) return;
    int64_t used = (int64_t)gap * (n - 1); double frsum = 0;
    for (int i = 0; i < n; i++) {
        track *k = &t[i];
        if (k->mink == TK_PX) k->base = k->minv; else if (k->mink == TK_PCT && avail >= 0) k->base = (lu)((int64_t)avail * k->minv / 6400);
        if (k->maxk == TK_PX) { k->limit = k->maxv; } else if (k->maxk == TK_PCT && avail >= 0) k->limit = (lu)((int64_t)avail * k->maxv / 6400);
        if (k->fit && k->limit > k->maxv) k->limit = k->maxv;
        if (k->limit < k->base) k->limit = k->base;
        if (k->maxk == TK_FR) frsum += k->maxv / 64.0; else used += k->base;
    }
    if (avail < 0) { for (int i = 0; i < n; i++) if (t[i].maxk != TK_FR) t[i].base = t[i].limit; return; }
    for (int round = 0; round < 8; round++) {
        int64_t rest = (int64_t)avail - used; if (rest <= 0) break;
        int m = 0; for (int i = 0; i < n; i++) if (t[i].maxk != TK_FR && t[i].limit > t[i].base) m++;
        if (!m) break;
        lu each = (lu)(rest / m); if (each < 1) break;
        for (int i = 0; i < n; i++) if (t[i].maxk != TK_FR && t[i].limit > t[i].base) { lu add = t[i].limit - t[i].base; if (add > each) add = each; t[i].base += add; used += add; }
    }
    if (frsum > 0) {
        uint8_t fixed[MAX_TRACKS]; memset(fixed, 0, (size_t)n);
        for (int round = 0; round < 8; round++) {
            double sum = 0; int64_t rest = (int64_t)avail - used;
            for (int i = 0; i < n; i++) if (t[i].maxk == TK_FR) { if (fixed[i]) rest -= t[i].base; else sum += t[i].maxv / 64.0; }
            if (sum <= 0) break;
            double unit = rest > 0 ? (double)rest / (sum < 1 ? 1 : sum) : 0; int again = 0;
            for (int i = 0; i < n; i++) if (t[i].maxk == TK_FR && !fixed[i] && unit * (t[i].maxv / 64.0) < t[i].base) { fixed[i] = 1; again = 1; }
            if (again) continue;
            for (int i = 0; i < n; i++) if (t[i].maxk == TK_FR && !fixed[i]) t[i].base = (lu)(unit * (t[i].maxv / 64.0));
            break;
        }
    } else if (stretch) {
        int64_t rest = (int64_t)avail - used; int m = 0; for (int i = 0; i < n; i++) if (t[i].maxk == TK_AUTO && !t[i].fit) m++;
        if (rest > 0 && m) for (int i = 0; i < n; i++) if (t[i].maxk == TK_AUTO && !t[i].fit) t[i].base += (lu)(rest / m);
    }
}
static void grow_tracks(track *t, int from, int span, int n, lu need, lu gap, int limit) {
    if (from + span > n) span = n - from; if (span <= 0) return;
    int64_t have = (int64_t)gap * (span - 1); int m = 0;
    for (int i = from; i < from + span; i++) { if (t[i].maxk == TK_FR && span > 1) return; have += limit ? t[i].limit : t[i].base; if (t[i].maxk != TK_PX && t[i].maxk != TK_PCT) m++; }
    if (need <= have || !m) return;
    lu each = (lu)((need - have) / m);
    for (int i = from; i < from + span; i++) if (t[i].maxk != TK_PX && t[i].maxk != TK_PCT) { if (limit) t[i].limit += each; else t[i].base += each; }
}
static lu grid_layout(layout *L, uint32_t id) {
    lbox *box = lb_box(L, id); const cstyle *bc = cs_style(L->s, box->style);
    lu cw = box->w, ch = box->spec_h;
    lu vbp = box->bt + box->bb + box->pt + box->pb;
    lu minh = len_of(&bc->min_h, -1, vbp, bc->box_sizing);
    lu colgap = max0(len_of(&bc->col_gap, cw, 0, 0)), rowgap = max0(len_of(&bc->row_gap, ch, 0, 0));
    vec items, cols, rows, areas, acols, arows, cnames, rnames; vec_init(&cnames, MEM_LAYOUT); vec_init(&rnames, MEM_LAYOUT); vec_init(&items, MEM_LAYOUT); vec_init(&cols, MEM_LAYOUT); vec_init(&rows, MEM_LAYOUT); vec_init(&areas, MEM_LAYOUT); vec_init(&acols, MEM_LAYOUT); vec_init(&arows, MEM_LAYOUT);
    occ oc; vec_init(&oc.bits, MEM_LAYOUT);
    int arow_n = 0, acol_n = 0; if (bc->grid_areas) parse_areas(cs_extra(L->s, bc->grid_areas), &areas, &arow_n, &acol_n);
    tparse tp = { 0, bc, { bc->font_size / 64.0, 16, L->vw / 64.0, L->vh / 64.0 }, &cols, 0, 0, cw, colgap, 0, &cnames };
    { const cstyle *rc = cs_style(L->s, lb_box(L, L->root)->style); tp.cx.rem = rc->font_size / 64.0; }
    if (bc->grid_cols) { const char *p = cs_extra(L->s, bc->grid_cols); parse_tracks(&tp, &p, 0); }
    int autofit = tp.autofit;
    tp.out = &rows; tp.lines = &rnames; tp.avail = ch >= 0 ? ch : 0; tp.gap = rowgap; tp.autorep = 0; if (bc->grid_rows) { const char *p = cs_extra(L->s, bc->grid_rows); parse_tracks(&tp, &p, 0); }
    tp.out = &acols; tp.lines = 0; tp.avail = cw; if (bc->grid_acols) { const char *p = cs_extra(L->s, bc->grid_acols); parse_tracks(&tp, &p, 0); }
    tp.out = &arows; tp.avail = ch >= 0 ? ch : 0; if (bc->grid_arows) { const char *p = cs_extra(L->s, bc->grid_arows); parse_tracks(&tp, &p, 0); }
    int ex_c = (int)cols.len > acol_n ? (int)cols.len : acol_n, ex_r = (int)rows.len > arow_n ? (int)rows.len : arow_n;
    int n = (int)collect(L, id, cw, &items); item *v = (item *)items.data;
    int column_flow = bc->grid_flow & 1, dense = bc->grid_flow & 2;
    int ncols = ex_c, nrows = ex_r;
    for (int i = 0; i < n; i++) {
        item *it = &v[i]; const cstyle *c = it->c;
        grid_axis(L->s, c->grid_cs, c->grid_ce, &areas, &cnames, ex_c, 0, &it->col, &it->cspan);
        grid_axis(L->s, c->grid_rs, c->grid_re, &areas, &rnames, ex_r, 1, &it->r, &it->rs);
        int ce = (it->col < 0 ? 0 : it->col) + it->cspan; if (!column_flow && ce > ncols) ncols = ce;
        int re = (it->r < 0 ? 0 : it->r) + it->rs; if (column_flow && re > nrows) nrows = re;
    }
    if (ncols < 1) ncols = 1; if (nrows < 1) nrows = 1;
    int minor = column_flow ? nrows : ncols; oc.nc = minor;
    for (int pass = 0; pass < 3; pass++) {
        int curmaj = 0, curmin = 0;
        for (int i = 0; i < n; i++) {
            item *it = &v[i];
            int *maj = column_flow ? &it->col : &it->r, *mino = column_flow ? &it->r : &it->col;
            int smaj = column_flow ? it->cspan : it->rs, smin = column_flow ? it->rs : it->cspan; if (smin > minor) smin = minor;
            int kind = *maj >= 0 && *mino >= 0 ? 0 : *maj >= 0 ? 1 : 2;
            if (it->frozen || kind != pass) continue;
            if (pass == 0) { if (*mino + smin > minor) *mino = minor - smin; }
            else if (pass == 1) { int x = 0; while (x + smin <= minor && !occ_free(&oc, *maj, x, smaj, smin)) x++; *mino = x + smin <= minor ? x : 0; }
            else {
                int y = dense ? 0 : curmaj, x = dense ? 0 : curmin;
                if (*mino >= 0) { if (!dense && *mino < curmin) y++; x = *mino; if (x + smin > minor) x = minor - smin; while (y < MAX_TRACKS && !occ_free(&oc, y, x, smaj, smin)) y++; }
                else for (int guard = 0; guard < 100000; guard++) { if (x + smin > minor) { x = 0; y++; continue; } if (occ_free(&oc, y, x, smaj, smin)) break; x++; }
                *maj = y; *mino = x; curmaj = y; curmin = x + smin;
            }
            if (*maj > MAX_TRACKS - smaj) *maj = MAX_TRACKS - smaj;
            occ_set(&oc, *maj, *mino, smaj, smin); it->frozen = 1;
            if (column_flow) it->rs = smin; else it->cspan = smin;
        }
    }
    for (int i = 0; i < n; i++) { if (v[i].col + v[i].cspan > ncols) ncols = v[i].col + v[i].cspan; if (v[i].r + v[i].rs > nrows) nrows = v[i].r + v[i].rs; }
    if (ncols > MAX_TRACKS) ncols = MAX_TRACKS; if (nrows > MAX_TRACKS) nrows = MAX_TRACKS;
    if (autofit && !column_flow) { int last = 0; for (int i = 0; i < n; i++) if (v[i].col + v[i].cspan > last) last = v[i].col + v[i].cspan; if (last >= 1 && last < ncols) { ncols = last; cols.len = (uint32_t)last; } }
    for (int i = (int)cols.len; i < ncols; i++) { track *t = vec_push(&cols, sizeof(track)); if (!t) break; memset(t, 0, sizeof *t); if (acols.len) *t = ((track *)acols.data)[(i - (int)(cols.len - 1)) % acols.len]; }
    for (int i = (int)rows.len; i < nrows; i++) { track *t = vec_push(&rows, sizeof(track)); if (!t) break; memset(t, 0, sizeof *t); if (arows.len) *t = ((track *)arows.data)[(i - (int)(rows.len - 1)) % arows.len]; }
    ncols = (int)cols.len; nrows = (int)rows.len;
    track *tc = (track *)cols.data, *tr = (track *)rows.data;
    lu content = 0;
    if (ncols && nrows) {
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < n; i++) {
            item *it = &v[i]; if ((it->cspan > 1) != pass || it->col >= ncols) continue;
            int need = 0; for (int k = it->col; k < it->col + it->cspan && k < ncols; k++) if (tc[k].mink == TK_AUTO || tc[k].mink == TK_MINC || tc[k].mink == TK_MAXC || tc[k].maxk == TK_AUTO || tc[k].maxk == TK_MINC || tc[k].maxk == TK_MAXC || tc[k].maxk == TK_FR) need = 1;
            if (!need) continue;
            lbox *b = lb_box(L, it->id); lu extra = b->bl + b->br + b->pl + b->pr + b->ml + b->mr, mn, mx;
            lu spec = len_of(&it->c->width, -1, b->bl + b->br + b->pl + b->pr, it->c->box_sizing);
            if (spec >= 0) mn = mx = spec; else lb_intrinsic(L, it->id, &mn, &mx);
            mn += extra; mx += extra;
            if (it->cspan == 1) {
                track *k = &tc[it->col];
                if (k->mink == TK_AUTO && it->c->overflow == OV_VISIBLE) { lu m = k->maxk == TK_PX && mn > k->maxv ? k->maxv : mn; if (m > k->base) k->base = m; }
                else if (k->mink == TK_MINC) { if (mn > k->base) k->base = mn; } else if (k->mink == TK_MAXC) { if (mx > k->base) k->base = mx; }
                lu lim = k->maxk == TK_MINC ? mn : mx; if (k->maxk != TK_PX && k->maxk != TK_PCT && lim > k->limit) k->limit = lim;
            } else { grow_tracks(tc, it->col, it->cspan, ncols, mn, colgap, 0); grow_tracks(tc, it->col, it->cspan, ncols, mx, colgap, 1); }
        }
        int jc = bc->justify_content;
        size_tracks(tc, ncols, cw, colgap, jc == AL_NORMAL || jc == AL_STRETCH);
        { int64_t tot = (int64_t)colgap * (ncols - 1); for (int i = 0; i < ncols; i++) tot += tc[i].base;
          lu lead = 0, between = 0; if (tot < cw) distribute(jc == AL_NORMAL || jc == AL_STRETCH ? AL_START : jc, (lu)(cw - tot), ncols, &lead, &between);
          lu x = lead; for (int i = 0; i < ncols; i++) { tc[i].pos = x; x += tc[i].base + colgap + between; } }
        for (int i = 0; i < n; i++) {
            item *it = &v[i]; if (it->col >= ncols) it->col = ncols - 1; if (it->col + it->cspan > ncols) it->cspan = ncols - it->col; if (it->r >= nrows) it->r = nrows - 1; if (it->r + it->rs > nrows) it->rs = nrows - it->r;
            lbox *b = lb_box(L, it->id); const cstyle *c = it->c;
            lu aw = tc[it->col + it->cspan - 1].pos + tc[it->col + it->cspan - 1].base - tc[it->col].pos;
            lu hbp = b->bl + b->br + b->pl + b->pr, vb = b->bt + b->bb + b->pt + b->pb; lb_resolve_box(L, b, aw);
            it->bpm = hbp; it->bpc = vb; it->main = aw;
            int js = c->justify_self ? c->justify_self : bc->justify_items;
            lu w = len_of(&c->width, aw, hbp, c->box_sizing), av = max0(aw - hbp - b->ml - b->mr);
            if (w < 0) {
                if (b->type == BT_REPLACED) { lu rh; lb_replaced_size(L, it->id, av, &w, &rh); if (w > av) w = av; }
                else if ((js == AL_NORMAL || js == AL_STRETCH) && c->margin[3].t != LT_AUTO && c->margin[1].t != LT_AUTO) w = av;
                else { lu mn, mx; lb_intrinsic(L, it->id, &mn, &mx); w = mx < av ? mx : (mn > av ? mn : av); }
            }
            { lu maxw = c->max_w.t == LT_NONE ? -1 : len_of(&c->max_w, aw, hbp, c->box_sizing), minw = len_of(&c->min_w, aw, hbp, c->box_sizing); if (maxw >= 0 && w > maxw) w = maxw; if (minw > 0 && w < minw) w = minw; }
            it->w = w;
            lu sh = len_of(&c->height, -1, vb, c->box_sizing);
            layout_item(L, it->id, w, sh); b = lb_box(L, it->id); it->h = b->h;
            { lu mn = len_of(&c->min_h, -1, vb, c->box_sizing); if (mn > 0 && it->h < mn) { it->h = mn; b->h = mn; } }
        }
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < n; i++) {
            item *it = &v[i]; if ((it->rs > 1) != pass) continue;
            lbox *b = lb_box(L, it->id); lu o = it->h + it->bpc + b->mt + b->mb;
            if (it->rs == 1) { track *k = &tr[it->r]; if (k->mink != TK_PX && !(k->mink == TK_PCT && ch >= 0) && o > k->base) k->base = o; if (k->maxk != TK_PX && o > k->limit) k->limit = o; }
            else { grow_tracks(tr, it->r, it->rs, nrows, o, rowgap, 0); }
        }
        for (int i = 0; i < nrows; i++) if (tr[i].limit < tr[i].base) tr[i].limit = tr[i].base;
        lu rh_avail = ch >= 0 ? ch : (minh > 0 ? minh : -1);
        if (rh_avail >= 0) { int64_t tot = (int64_t)rowgap * (nrows - 1); for (int i = 0; i < nrows; i++) tot += tr[i].maxk == TK_PX ? tr[i].maxv : tr[i].base; if (ch < 0 && tot >= rh_avail) rh_avail = -1; }
        if (rh_avail >= 0) size_tracks(tr, nrows, rh_avail, rowgap, bc->align_content == AL_NORMAL || bc->align_content == AL_STRETCH);
        else {
            double unit = 0; for (int i = 0; i < nrows; i++) if (tr[i].maxk == TK_FR && tr[i].maxv > 0) { double u = tr[i].base / (tr[i].maxv / 64.0); if (u > unit) unit = u; }
            for (int i = 0; i < nrows; i++) { track *k = &tr[i]; if (k->maxk == TK_FR) k->base = (lu)(unit * (k->maxv / 64.0)); else if (k->maxk == TK_PX) k->base = k->maxv > k->base || k->mink == TK_PX ? (k->maxv > k->base ? k->maxv : k->base) : k->base; else if (k->mink == TK_PX && k->minv > k->base) k->base = k->minv; }
        }
        { int64_t tot = (int64_t)rowgap * (nrows - 1); for (int i = 0; i < nrows; i++) tot += tr[i].base;
          lu lead = 0, between = 0; if (rh_avail >= 0 && tot < rh_avail) distribute(bc->align_content == AL_NORMAL || bc->align_content == AL_STRETCH ? AL_START : bc->align_content, (lu)(rh_avail - tot), nrows, &lead, &between);
          lu y = lead; for (int i = 0; i < nrows; i++) { tr[i].pos = y; y += tr[i].base + rowgap + between; }
          content = y - rowgap - between; if (rh_avail > content) content = rh_avail; }
        for (int i = 0; i < n; i++) {
            item *it = &v[i]; lbox *b = lb_box(L, it->id); const cstyle *c = it->c;
            lu ah = tr[it->r + it->rs - 1].pos + tr[it->r + it->rs - 1].base - tr[it->r].pos;
            int as = c->align_self ? c->align_self : bc->align_items, js = c->justify_self ? c->justify_self : bc->justify_items;
            lu freex = it->main - it->w - it->bpm - b->ml - b->mr, x = tc[it->col].pos + b->ml, y = tr[it->r].pos + b->mt;
            if (c->margin[3].t == LT_AUTO && c->margin[1].t == LT_AUTO) x += max0(freex / 2); else if (c->margin[3].t == LT_AUTO) x += max0(freex); else if (js == AL_CENTER) x += freex / 2; else if (js == AL_END) x += freex;
            if ((as == AL_NORMAL || as == AL_STRETCH) && c->height.t == LT_AUTO && b->type != BT_REPLACED && !c->aspect && c->margin[0].t != LT_AUTO && c->margin[2].t != LT_AUTO) {
                lu h = max0(ah - it->bpc - b->mt - b->mb); lu mx = c->max_h.t == LT_NONE ? -1 : len_of(&c->max_h, ah, it->bpc, c->box_sizing); if (mx >= 0 && h > mx) h = mx; set_height(L, it, h);
            }
            lu freey = ah - it->h - it->bpc - b->mt - b->mb;
            if (c->margin[0].t == LT_AUTO && c->margin[2].t == LT_AUTO) y += max0(freey / 2); else if (c->margin[0].t == LT_AUTO) y += max0(freey); else if (as == AL_CENTER) y += freey / 2; else if (as == AL_END) y += freey;
            place(L, it, cw, x, y);
        }
    }
    vec_free(&items, sizeof(item)); vec_free(&cols, sizeof(track)); vec_free(&rows, sizeof(track)); vec_free(&areas, sizeof(area)); vec_free(&acols, sizeof(track)); vec_free(&arows, sizeof(track)); vec_free(&oc.bits, 1); vec_free(&cnames, sizeof(gline)); vec_free(&rnames, sizeof(gline));
    return content;
}

int lb_is_flex_or_grid(const cstyle *c) { return is_container(c); }
lu lb_flex_grid(layout *L, uint32_t id) { return is_grid(cs_style(L->s, lb_box(L, id)->style)) ? grid_layout(L, id) : flex_layout(L, id); }

void lb_flex_intrinsic(layout *L, uint32_t id, lu *minw, lu *maxw) {
    lbox *box = lb_box(L, id); const cstyle *bc = cs_style(L->s, box->style);
    int grid = is_grid(bc), row = !grid && bc->flex_dir < 2;
    lu gap = max0(len_of(&bc->col_gap, -1, 0, 0));
    int ncols = 1, fixed = 0; lu colw = 0;
    if (grid && bc->grid_cols) {
        vec cols; vec_init(&cols, MEM_LAYOUT);
        tparse tp = { 0, bc, { bc->font_size / 64.0, 16, L->vw / 64.0, L->vh / 64.0 }, &cols, 0, 0, 0, gap, 0, 0 };
        const char *p = cs_extra(L->s, bc->grid_cols); parse_tracks(&tp, &p, 0);
        if (cols.len && !tp.autorep) { ncols = (int)cols.len; fixed = 1; for (uint32_t i = 0; i < cols.len; i++) { const track *t = (const track *)cols.data + i; if (t->maxk != TK_PX) fixed = 0; else colw += t->maxv; } }
        vec_free(&cols, sizeof(track));
    } else if (grid && (bc->grid_flow & 1)) row = 1;
    lu mn = 0, mx = 0; int n = 0; lu rmn = 0, rmx = 0;
    for (uint32_t k = box->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); if (kb->type == BT_ABSPOS_ANCHOR || (kb->flags & BF_ABS) || kb->type == BT_TEXT || kb->type == BT_MARKER || kb->type == BT_BR) continue;
        lu a, b; lb_child_intr(L, k, &a, &b); kb = lb_box(L, k);
        if (row) { if (bc->flex_wrap && !grid) { if (a > mn) mn = a; } else mn += a + (n ? gap : 0); mx += b + (n ? gap : 0); }
        else if (grid) { rmn += a; rmx += b; if ((n + 1) % ncols == 0) { lu g = gap * (ncols - 1); if (rmn + g > mn) mn = rmn + g; if (rmx + g > mx) mx = rmx + g; rmn = rmx = 0; } }
        else { if (a > mn) mn = a; if (b > mx) mx = b; }
        n++;
    }
    if (grid && !row) { lu g = gap * (ncols - 1); if (rmn && rmn + g > mn) mn = rmn + g; if (rmx && rmx + g > mx) mx = rmx + g; }
    if (fixed) mn = mx = colw + gap * (ncols - 1);
    if (mx < mn) mx = mn;
    *minw = mn; *maxw = mx;
}
