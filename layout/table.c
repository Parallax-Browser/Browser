#include "lint.h"
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t box; int row, col, cs, rs; lu mn, mx, pct, fixw; } tcell;
typedef struct { uint32_t box; lu h, y, base; } trow;
typedef struct { lu mn, mx, pct, fixw, w, x; int has_cell; } tcol;
typedef struct { int collapse; layout *L; vec cells, rows, cols, occ; int nrows, ncols; uint32_t caption_top[4], caption_bot[4]; int ntop, nbot; uint32_t colbox[4096]; int ncolbox; } TS;

static int attr_n(dom_document *d, uint32_t el, uint32_t a, int def, int maxv) { const char *v = el ? dom_attr_a(d, el, a) : 0; if (!v) return def; int n = atoi(v); if (n < 1) return def; return n > maxv ? maxv : n; }
static lu max0(lu v) { return v < 0 ? 0 : v; }

static void ts_free(TS *t) { vec_free(&t->cells, sizeof(tcell)); vec_free(&t->rows, sizeof(trow)); vec_free(&t->cols, sizeof(tcol)); vec_free(&t->occ, 1); }
static int occ_get(TS *t, int r, int c, int cap) { return *(uint8_t *)vec_at(&t->occ, 1, (uint32_t)(r * cap + c)); }

static int ts_build(TS *t, uint32_t tid) {
    layout *L = t->L; lbox *tb = lb_box(L, tid); dom_document *d = L->d;
    vec_init(&t->cells, MEM_LAYOUT); vec_init(&t->rows, MEM_LAYOUT); vec_init(&t->cols, MEM_LAYOUT); vec_init(&t->occ, MEM_LAYOUT);
    uint32_t order[3][1] = { { 0 }, { 0 }, { 0 } }; (void)order;
    uint32_t rowids[4096]; int nr = 0, pass;
    for (pass = 0; pass < 3; pass++) {
        for (uint32_t k = tb->first; k; k = lb_box(L, k)->next) {
            lbox *kb = lb_box(L, k); if (kb->flags & (BF_FLOAT | BF_ABS)) continue;
            const cstyle *c = cs_style(L->s, kb->style);
            if (kb->type == BT_TCAPTION) { if (pass == 0) { if (c->caption_side == 1) { if (t->nbot < 4) t->caption_bot[t->nbot++] = k; } else if (t->ntop < 4) t->caption_top[t->ntop++] = k; } continue; }
            if (kb->type == BT_TCOL || kb->type == BT_TCOLGROUP) { if (pass == 0 && t->ncolbox < 4096) { if (kb->type == BT_TCOL) t->colbox[t->ncolbox++] = k; else { int added = 0; for (uint32_t q = kb->first; q; q = lb_box(L, q)->next) if (lb_box(L, q)->type == BT_TCOL && t->ncolbox < 4096) { t->colbox[t->ncolbox++] = q; added = 1; } if (!added) { int sp = attr_n(d, kb->node, dom_a_atom[A_span], 1, 100); for (int i = 0; i < sp && t->ncolbox < 4096; i++) t->colbox[t->ncolbox++] = k; } } } continue; }
            if (kb->type == BT_TROW) { if (pass == 1 && nr < 4096) rowids[nr++] = k; continue; }
            if (kb->type == BT_TROWGROUP) {
                int hdr = c->display == D_TABLE_HEADER_GROUP, ftr = c->display == D_TABLE_FOOTER_GROUP;
                int want = hdr ? 0 : ftr ? 2 : 1; if (want != pass) continue;
                for (uint32_t q = kb->first; q; q = lb_box(L, q)->next) if (lb_box(L, q)->type == BT_TROW && nr < 4096) rowids[nr++] = q;
            }
        }
    }
    t->nrows = nr;
    int cap = 0; int ncells = 0;
    for (int r = 0; r < nr; r++) for (uint32_t q = lb_box(L, rowids[r])->first; q; q = lb_box(L, q)->next) if (lb_box(L, q)->type == BT_TCELL) { cap += attr_n(d, lb_box(L, q)->node, dom_a_atom[A_colspan], 1, 1000); ncells++; }
    if (cap > 2048) cap = 2048; if (cap < 1) cap = 1;
    if ((int64_t)nr * cap > (4 << 20)) return 0;
    for (uint32_t i = 0; i < (uint32_t)(nr * cap); i++) { uint8_t *z = vec_push(&t->occ, 1); if (!z) return 0; *z = 0; }
    int ncols = 0;
    for (int r = 0; r < nr; r++) {
        trow *tr = vec_push(&t->rows, sizeof(trow)); if (!tr) return 0; tr->box = rowids[r]; tr->h = 0; tr->y = 0; tr->base = 0;
        int col = 0;
        for (uint32_t q = lb_box(L, rowids[r])->first; q; q = lb_box(L, q)->next) {
            lbox *cb = lb_box(L, q); if (cb->type != BT_TCELL) continue;
            while (col < cap && occ_get(t, r, col, cap)) col++;
            int cs = cb->node ? attr_n(d, cb->node, dom_a_atom[A_colspan], 1, 1000) : 1, rs = cb->node ? attr_n(d, cb->node, dom_a_atom[A_rowspan], 1, 1000) : 1;
            if (rs == 0) rs = 1; if (col + cs > cap) cs = cap - col; if (cs < 1) continue; if (r + rs > nr) rs = nr - r;
            for (int rr = r; rr < r + rs; rr++) for (int cc = col; cc < col + cs; cc++) *(uint8_t *)vec_at(&t->occ, 1, (uint32_t)(rr * cap + cc)) = 1;
            tcell *tc = vec_push(&t->cells, sizeof(tcell)); if (!tc) return 0;
            tc->box = q; tc->row = r; tc->col = col; tc->cs = cs; tc->rs = rs; tc->mn = tc->mx = tc->pct = tc->fixw = 0;
            col += cs; if (col > ncols) ncols = col;
        }
    }
    if (t->ncolbox > ncols) ncols = t->ncolbox;
    t->ncols = ncols;
    for (int i = 0; i < ncols; i++) { tcol *c = vec_push(&t->cols, sizeof(tcol)); if (!c) return 0; memset(c, 0, sizeof *c); c->pct = -1; c->fixw = -1; }
    (void)ncells;
    return 1;
}

static int bpri(int s) { switch (s) { case B_DOUBLE: return 8; case B_SOLID: return 7; case B_DASHED: return 6; case B_DOTTED: return 5; case B_RIDGE: return 4; case B_OUTSET: return 3; case B_GROOVE: return 2; case B_INSET: return 1; default: return 0; } }
typedef struct { lu w; uint8_t s; uint32_t c; } bsel;
static void bpick(bsel *cur, lu w, int s, uint32_t col) {
    if (s == B_NONE) return;
    if (cur->s == B_HIDDEN) return;
    if (s == B_HIDDEN) { cur->w = 0; cur->s = B_HIDDEN; cur->c = col; return; }
    if (w > cur->w || (w == cur->w && bpri(s) > bpri(cur->s)) || cur->s == B_NONE) { if (w >= cur->w || cur->s == B_NONE) { cur->w = w; cur->s = (uint8_t)s; cur->c = col; } }
}
static void collapse_borders(TS *t, uint32_t tid) {
    layout *L = t->L; lbox *tb = lb_box(L, tid); int nr = t->nrows, nc = t->ncols;
    bsel *h = calloc((size_t)(nr + 1) * (size_t)(nc ? nc : 1), sizeof(bsel)), *v = calloc((size_t)(nr ? nr : 1) * (size_t)(nc + 1), sizeof(bsel));
    if (!h || !v) { free(h); free(v); return; }
#define H(r, c) h[(r) * nc + (c)]
#define V(r, c) v[(r) * (nc + 1) + (c)]
    const cstyle *tc = cs_style(L->s, tb->style);
    for (int c = 0; c < nc; c++) { bpick(&H(0, c), tb->bt, tb->bs[0], tb->bc[0]); bpick(&H(nr, c), tb->bb, tb->bs[2], tb->bc[2]); }
    for (int r = 0; r < nr; r++) { bpick(&V(r, 0), tb->bl, tb->bs[3], tb->bc[3]); bpick(&V(r, nc), tb->br, tb->bs[1], tb->bc[1]); }
    (void)tc;
    for (uint32_t i = 0; i < t->cells.len; i++) {
        tcell *c = vec_at(&t->cells, sizeof(tcell), i); lbox *b = lb_box(L, c->box); const cstyle *cc = cs_style(L->s, b->style);
        lb_resolve_box(L, b, 0);
        for (int k = 0; k < c->cs; k++) { bpick(&H(c->row, c->col + k), cc->border_w[0], cc->border_style[0], cc->border_c[0]); bpick(&H(c->row + c->rs, c->col + k), cc->border_w[2], cc->border_style[2], cc->border_c[2]); }
        for (int k = 0; k < c->rs; k++) { bpick(&V(c->row + k, c->col), cc->border_w[3], cc->border_style[3], cc->border_c[3]); bpick(&V(c->row + k, c->col + c->cs), cc->border_w[1], cc->border_style[1], cc->border_c[1]); }
    }
    for (uint32_t i = 0; i < t->cells.len; i++) {
        tcell *c = vec_at(&t->cells, sizeof(tcell), i); lbox *b = lb_box(L, c->box);
        bsel *top = &H(c->row, c->col), *bot = &H(c->row + c->rs, c->col), *lf = &V(c->row, c->col), *rt = &V(c->row, c->col + c->cs);
        b->bt = top->w / 2; b->bs[0] = top->s; b->bc[0] = top->c; b->bb = (bot->w + 1) / 2; b->bs[2] = bot->s; b->bc[2] = bot->c;
        b->bl = lf->w / 2; b->bs[3] = lf->s; b->bc[3] = lf->c; b->br = (rt->w + 1) / 2; b->bs[1] = rt->s; b->bc[1] = rt->c;
    }
    lu mt = 0, mb = 0, ml = 0, mr = 0;
    for (int c = 0; c < nc; c++) { if (H(0, c).w > mt) mt = H(0, c).w; if (H(nr, c).w > mb) mb = H(nr, c).w; }
    for (int r = 0; r < nr; r++) { if (V(r, 0).w > ml) ml = V(r, 0).w; if (V(r, nc).w > mr) mr = V(r, nc).w; }
    if (nc && nr) { tb->bt = mt / 2; tb->bb = (mb + 1) / 2; tb->bl = ml / 2; tb->br = (mr + 1) / 2; bsel *a = &H(0, 0); tb->bs[0] = a->s; tb->bc[0] = a->c; a = &H(nr, 0); tb->bs[2] = a->s; tb->bc[2] = a->c; a = &V(0, 0); tb->bs[3] = a->s; tb->bc[3] = a->c; a = &V(0, nc); tb->bs[1] = a->s; tb->bc[1] = a->c; }
    free(h); free(v);
#undef H
#undef V
}

static lu cell_extra_w(lbox *b) { return b->bl + b->br + b->pl + b->pr; }

static void measure_cells(TS *t, uint32_t tid, int *fixed_widths_only) {
    layout *L = t->L; (void)tid; (void)fixed_widths_only;
    for (uint32_t i = 0; i < t->cells.len; i++) {
        tcell *c = vec_at(&t->cells, sizeof(tcell), i); lbox *b = lb_box(L, c->box); const cstyle *cs = cs_style(L->s, b->style);
        if (!t->collapse) lb_resolve_box(L, b, 0);
        lu mn, mx; lb_intrinsic(L, c->box, &mn, &mx);
        lu ex = cell_extra_w(b); c->mn = mn + ex; c->mx = mx + ex;
        c->pct = -1; c->fixw = -1;
        if (cs->width.t == LT_PX) { c->fixw = cs->width.v + ex; if (c->fixw > c->mn) c->mx = c->fixw; else c->mx = c->mn; }
        else if (cs->width.t == LT_PCT) c->pct = cs->width.v;
        if (cs->white_space == WS_NOWRAP || cs->white_space == WS_PRE) c->mn = c->mx;
        if (c->mx < c->mn) c->mx = c->mn;
    }
}

static void col_constraints(TS *t) {
    int nc = t->ncols; layout *L = t->L;
    for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t->cols, sizeof(tcol), (uint32_t)i); c->mn = c->mx = 0; c->pct = -1; c->fixw = -1; c->has_cell = 0; }
    for (int i = 0; i < t->ncolbox && i < nc; i++) { lbox *cb = lb_box(L, t->colbox[i]); const cstyle *cs = cs_style(L->s, cb->style); tcol *c = vec_at(&t->cols, sizeof(tcol), (uint32_t)i); if (cs->width.t == LT_PX) c->fixw = cs->width.v; else if (cs->width.t == LT_PCT) c->pct = cs->width.v; }
    for (uint32_t i = 0; i < t->cells.len; i++) {
        tcell *c = vec_at(&t->cells, sizeof(tcell), i); if (c->cs != 1) continue;
        tcol *col = vec_at(&t->cols, sizeof(tcol), (uint32_t)c->col); col->has_cell = 1;
        if (c->mn > col->mn) col->mn = c->mn; if (c->mx > col->mx) col->mx = c->mx;
        if (c->pct >= 0 && c->pct > col->pct) col->pct = c->pct;
        if (c->fixw >= 0 && c->fixw > col->fixw && col->pct < 0) col->fixw = c->fixw;
    }
    for (uint32_t i = 0; i < t->cells.len; i++) {
        tcell *c = vec_at(&t->cells, sizeof(tcell), i); if (c->cs == 1) continue;
        lu smn = 0, smx = 0; for (int k = 0; k < c->cs; k++) { tcol *col = vec_at(&t->cols, sizeof(tcol), (uint32_t)(c->col + k)); smn += col->mn; smx += col->mx; }
        lu need_mn = c->mn - smn, need_mx = c->mx - smx;
        if (need_mn > 0) { for (int k = 0; k < c->cs; k++) { tcol *col = vec_at(&t->cols, sizeof(tcol), (uint32_t)(c->col + k)); col->mn += need_mn / c->cs + (k == c->cs - 1 ? need_mn % c->cs : 0); } }
        if (need_mx > 0) { for (int k = 0; k < c->cs; k++) { tcol *col = vec_at(&t->cols, sizeof(tcol), (uint32_t)(c->col + k)); col->mx += need_mx / c->cs + (k == c->cs - 1 ? need_mx % c->cs : 0); } }
        for (int k = 0; k < c->cs; k++) { tcol *col = vec_at(&t->cols, sizeof(tcol), (uint32_t)(c->col + k)); if (col->mx < col->mn) col->mx = col->mn; }
    }
    for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t->cols, sizeof(tcol), (uint32_t)i); if (c->fixw >= 0 && c->fixw > c->mn) { c->mx = c->fixw; } else if (c->fixw >= 0) c->mx = c->mn; if (c->mx < c->mn) c->mx = c->mn; }
}

static lu spacing_h(TS *t, lbox *tb) { const cstyle *c = cs_style(t->L->s, tb->style); return c->border_collapse ? 0 : c->spacing_h; }
static lu spacing_v(TS *t, lbox *tb) { const cstyle *c = cs_style(t->L->s, tb->style); return c->border_collapse ? 0 : c->spacing_v; }

static void totals(TS *t, lu *mn, lu *mx) {
    lu a = 0, b = 0; for (int i = 0; i < t->ncols; i++) { tcol *c = vec_at(&t->cols, sizeof(tcol), (uint32_t)i); a += c->mn; b += c->mx; }
    *mn = a; *mx = b;
}

void lb_table_intrinsic(layout *L, uint32_t id, lu *minw, lu *maxw) {
    TS t; memset(&t, 0, sizeof t); t.L = L; lbox *tb = lb_box(L, id); const cstyle *c = cs_style(L->s, tb->style);
    lb_resolve_box(L, tb, 0);
    if (!ts_build(&t, id)) { ts_free(&t); *minw = *maxw = 0; return; }
    t.collapse = c->border_collapse; if (t.collapse) collapse_borders(&t, id);
    measure_cells(&t, id, 0); col_constraints(&t);
    lu mn, mx; totals(&t, &mn, &mx); lu sp = spacing_h(&t, tb) * (t.ncols + 1);
    lu ex = 0;
    lu cap = 0; for (int i = 0; i < t.ntop; i++) { lu a, b2; lb_intrinsic(L, t.caption_top[i], &a, &b2); if (a > cap) cap = a; } for (int i = 0; i < t.nbot; i++) { lu a, b2; lb_intrinsic(L, t.caption_bot[i], &a, &b2); if (a > cap) cap = a; }
    mn += sp + ex; mx += sp + ex; if (cap > mn) mn = cap; if (cap > mx) mx = cap;
    if (c->width.t == LT_PX && c->width.v > mn) { mn = c->width.v; mx = c->width.v; }
    ts_free(&t); *minw = mn; *maxw = mx > mn ? mx : mn;
}

void lb_layout_table(layout *L, uint32_t id, lu avail_w, lu *out_w, lu *out_h, int shrink) {
    TS t; memset(&t, 0, sizeof t); t.L = L; lbox *tb = lb_box(L, id); const cstyle *tc = cs_style(L->s, tb->style);
    lb_resolve_box(L, tb, avail_w); (void)shrink;
    if (!ts_build(&t, id)) { ts_free(&t); *out_w = *out_h = 0; tb->w = tb->h = 0; return; }
    t.collapse = tc->border_collapse; if (t.collapse) collapse_borders(&t, id);
    measure_cells(&t, id, 0); col_constraints(&t);
    int nc = t.ncols, nr = t.nrows; lu sph = spacing_h(&t, tb), spv = spacing_v(&t, tb);
    lu hb = tb->bl + tb->br + tb->pl + tb->pr; lu sp = sph * (nc + 1);
    lu specw = lb_resolve_len(&tc->width, avail_w, -1);
    if (specw >= 0) { specw -= hb; if (specw < 0) specw = 0; }
    lu W;
    lu cmn, cmx; totals(&t, &cmn, &cmx);
    int fixed = tc->table_layout == 1 && specw >= 0;
    if (fixed) {
        W = specw; if (W < 0) W = 0;
        lu used = 0; int free_cols = 0;
        for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); c->w = -1; lu cw = -1; if (c->fixw >= 0) cw = c->fixw; else if (c->pct >= 0) cw = (lu)((int64_t)(W - sp) * c->pct / 6400);
            if (cw < 0) { for (uint32_t q = 0; q < t.cells.len; q++) { tcell *ce = vec_at(&t.cells, sizeof(tcell), q); if (ce->row == 0 && ce->col == i && ce->cs == 1) { if (ce->fixw >= 0) cw = ce->fixw; else if (ce->pct >= 0) cw = (lu)((int64_t)(W - sp) * ce->pct / 6400); break; } } }
            if (cw >= 0) { c->w = cw; used += cw; } else free_cols++; }
        lu rest = W - sp - used; if (rest < 0) rest = 0;
        for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w < 0) { c->w = free_cols ? rest / free_cols : 0; } }
        lu sum = 0; for (int i = 0; i < nc; i++) sum += ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)i))->w;
        if (free_cols == 0 && sum < W - sp && nc) { lu add = (W - sp - sum); for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); c->w += add / nc; } }
        if (sum + sp > W) W = sum + sp;
    } else {
        lu avail = avail_w - tb->ml - tb->mr - hb;
        if (specw >= 0) W = specw; else { lu want = cmx + sp;
            {
                int64_t used = 0, rest = 0, need = 0; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->pct < 0) { rest += c->mx; continue; }
                    int64_t pc = c->pct < 6400 - used ? c->pct : 6400 - used; used += pc; if (pc > 0) { int64_t n = (int64_t)c->mx * 6400 / pc; if (n > need) need = n; } else rest += c->mx; }
                if (used > 0 && rest > 0) { int64_t n = used < 6400 ? rest * 6400 / (6400 - used) : avail; if (n > need) need = n; }
                if (need + sp > want) want = need + sp < avail ? (lu)(need + sp) : avail; }
            W = want < avail ? want : avail; if (W < cmn + sp) W = cmn + sp; }
        if (specw >= 0 && W < cmn + sp) W = cmn + sp;
        { lu capmin = 0; for (int i = 0; i < t.ntop + t.nbot; i++) { uint32_t cid = i < t.ntop ? t.caption_top[i] : t.caption_bot[i - t.ntop]; lu a, b2; lb_intrinsic(L, cid, &a, &b2); lbox *cb = lb_box(L, cid); lb_resolve_box(L, cb, 0); a += cb->pl + cb->pr + cb->bl + cb->br + cb->ml + cb->mr; if (a > capmin) capmin = a; } if (W < capmin - hb) W = capmin - hb; }
        lu pct_used = 0; lu pct_min_rest = 0; (void)pct_min_rest;
        lu pct_left = 6400;
        for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); c->w = -1; if (c->pct >= 0) { lu pc = c->pct < pct_left ? c->pct : pct_left; pct_left -= pc; lu w = (lu)((int64_t)(W - sp) * pc / 6400); if (w < c->mn) w = c->mn; c->w = w; pct_used += w; } }
        {
            lu om = 0; int64_t ex = 0; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w < 0) om += c->mn; else ex += c->w - c->mn; }
            int64_t over = (int64_t)pct_used + om - (W - sp);
            if (over > 0 && ex > 0) { if (over > ex) over = ex; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w < 0) continue; lu cut = (lu)(over * (c->w - c->mn) / ex); c->w -= cut; pct_used -= cut; } }
        }
        lu rem = W - sp - pct_used; lu rmn = 0, rmx = 0; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w < 0) { rmn += c->mn; rmx += c->mx; } }
        if (rem < rmn) rem = rmn;
        lu amx = 0; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w < 0 && c->fixw < 0) amx += c->mx; }
        for (int i = 0; i < nc; i++) {
            tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); if (c->w >= 0) continue;
            if (rem >= rmx) { if (amx > 0 && c->fixw < 0) c->w = c->mx + (lu)((int64_t)(rem - rmx) * c->mx / amx); else if (amx > 0) c->w = c->mx; else c->w = rmx ? c->mx + (lu)((int64_t)(rem - rmx) * c->mx / rmx) : (lu)(nc ? rem / nc : 0); }
            else if (rmx > rmn) c->w = c->mn + (lu)((int64_t)(rem - rmn) * (c->mx - c->mn) / (rmx - rmn));
            else c->w = c->mn;
        }
        if (specw < 0 && 0) {}
        lu sum = 0; for (int i = 0; i < nc; i++) sum += ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)i))->w;
        if (nc && specw >= 0 && sum != W - sp && sum < W - sp) ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)(nc - 1)))->w += W - sp - sum;
        else W = sum + sp;
    }
    lu x = sph; for (int i = 0; i < nc; i++) { tcol *c = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); c->x = x; x += c->w + sph; }
    W = nc ? x : sph * 2;
    if (nc == 0) W = specw > 0 ? specw : 0;
    trow *rows = (trow *)t.rows.data;
    for (int r = 0; r < nr; r++) { rows[r].h = 0; rows[r].base = 0; const cstyle *rc = cs_style(L->s, lb_box(L, rows[r].box)->style); if (rc->height.t == LT_PX) rows[r].h = rc->height.v; }
    for (uint32_t i = 0; i < t.cells.len; i++) {
        tcell *c = vec_at(&t.cells, sizeof(tcell), i); lbox *b = lb_box(L, c->box); const cstyle *cs = cs_style(L->s, b->style);
        lu cw = 0; for (int k = 0; k < c->cs; k++) cw += ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)(c->col + k)))->w; cw += sph * (c->cs - 1);
        b->w = max0(cw - cell_extra_w(b)); b->spec_h = -1; b->type = BT_TCELL;
        lb_layout_block_bfc(L, c->box, cw, b->w, 0);
        lu outer = b->bt + b->pt + b->h + b->pb + b->bb;
        if (cs->height.t == LT_PX) { lu hh = cs->height.v + (L->d->quirks == 2 ? 0 : b->bt + b->pt + b->pb + b->bb); if (hh > outer) outer = hh; }
        if (c->rs == 1) { if (outer > rows[c->row].h) rows[c->row].h = outer; }
        lu bl = b->base != LU_MIN ? b->base : -1;
        if (cs->valign == VA_BASELINE && c->rs == 1 && bl >= 0 && bl > rows[c->row].base) rows[c->row].base = bl;
    }
    for (uint32_t i = 0; i < t.cells.len; i++) {
        tcell *c = vec_at(&t.cells, sizeof(tcell), i); if (c->rs == 1) continue; lbox *b = lb_box(L, c->box);
        lu outer = b->bt + b->pt + b->h + b->pb + b->bb, have = spv * (c->rs - 1); for (int k = 0; k < c->rs; k++) have += rows[c->row + k].h;
        if (outer > have) rows[c->row + c->rs - 1].h += outer - have;
    }
    lu spech = tc->height.t == LT_PX ? tc->height.v : -1;
    if (spech >= 0 && nr) {
        lu twd = W + hb, capsum = 0;
        for (int i = 0; i < t.ntop + t.nbot; i++) { uint32_t cid = i < t.ntop ? t.caption_top[i] : t.caption_bot[i - t.ntop]; lbox *cb = lb_box(L, cid); lb_resolve_box(L, cb, twd); cb->w = max0(twd - cb->bl - cb->br - cb->pl - cb->pr - cb->ml - cb->mr); cb->spec_h = -1; lb_layout_block_bfc(L, cid, twd, cb->w, 0); capsum += cb->mt + cb->bt + cb->pt + cb->h + cb->pb + cb->bb + cb->mb; }
        lu cur = spv * (nr + 1); for (int r = 0; r < nr; r++) cur += rows[r].h;
        lu avail_grid = spech - (tb->bt + tb->pt + tb->pb + tb->bb) - capsum;
        if (avail_grid > cur) { lu extra = avail_grid - cur; lu per = extra / nr; for (int r = 0; r < nr; r++) rows[r].h += per + (r == nr - 1 ? extra - per * nr : 0); }
    }
    lu y = spv; for (int r = 0; r < nr; r++) { rows[r].y = y; y += rows[r].h + spv; }
    lu grid_h = nr ? y : 0;
    if (!nr && spech > tb->bt + tb->pt + tb->pb + tb->bb) grid_h = spech - (tb->bt + tb->pt + tb->pb + tb->bb);
    uint32_t last_grp = 0; lu grp_y = 0, grp_top = 0; (void)grp_top;
    for (int r = 0; r < nr; r++) {
        lbox *rb = lb_box(L, rows[r].box); lbox *gb = lb_box(L, rb->parent); int ingrp = gb->type == BT_TROWGROUP;
        if (ingrp && rb->parent != last_grp) { last_grp = rb->parent; grp_y = rows[r].y; gb->x = sph; gb->y = grp_y; gb->w = W - 2 * sph; }
        if (ingrp) { gb->h = rows[r].y + rows[r].h - grp_y; }
        lu gy = ingrp ? grp_y : 0;
        rb->type = BT_TROW; rb->x = ingrp ? 0 : sph; rb->y = rows[r].y - gy; rb->w = W - 2 * sph; rb->h = rows[r].h; rb->bt = rb->bb = rb->bl = rb->br = rb->pt = rb->pb = rb->pl = rb->pr = rb->ml = rb->mr = rb->mt = rb->mb = 0;
        if (ingrp) { gb->bt = gb->bb = gb->bl = gb->br = gb->pt = gb->pb = gb->pl = gb->pr = gb->ml = gb->mr = gb->mt = gb->mb = 0; }
        rb->flags |= BF_PLACED;
    }
    for (uint32_t i = 0; i < t.cells.len; i++) {
        tcell *c = vec_at(&t.cells, sizeof(tcell), i); lbox *b = lb_box(L, c->box); const cstyle *cs = cs_style(L->s, b->style);
        lu cw = 0, ch = 0; for (int k = 0; k < c->cs; k++) cw += ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)(c->col + k)))->w; cw += sph * (c->cs - 1);
        for (int k = 0; k < c->rs; k++) ch += rows[c->row + k].h; ch += spv * (c->rs - 1);
        lu content_outer = b->bt + b->pt + b->h + b->pb + b->bb, extra = ch - content_outer, shift = 0;
        if (extra > 0) {
            switch (cs->valign) { case VA_MIDDLE: shift = extra / 2; break; case VA_BOTTOM: shift = extra; break;
                case VA_BASELINE: if (c->rs == 1 && b->base != LU_MIN) { shift = rows[c->row].base - b->base; if (shift < 0) shift = 0; if (shift > extra) shift = extra; } break; default: break; }
        }
        b->pt += shift; b->w = cw - cell_extra_w(b); b->h = ch - (b->bt + b->pt + b->pb + b->bb); if (b->h < 0) b->h = 0;
        b->x = ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)c->col))->x - sph; b->y = 0; b->flags |= BF_PLACED;
        b->ml = b->mr = b->mt = b->mb = 0;
        lbox *rb = lb_box(L, b->parent); if (rb->type == BT_TROW) { lbox *gb = lb_box(L, rb->parent); (void)gb; }
        lu top_in_row = 0; (void)top_in_row;
        b->y = 0;
        if (b->abs_first) lb_do_abs(L, c->box);
    }
    lu twidth = W + hb; lu cy = 0;
    for (int i = 0; i < t.ntop; i++) { lbox *cb = lb_box(L, t.caption_top[i]); lb_resolve_box(L, cb, twidth); cb->w = max0(twidth - cb->bl - cb->br - cb->pl - cb->pr - cb->ml - cb->mr); cb->spec_h = -1; lb_layout_block_bfc(L, t.caption_top[i], twidth, cb->w, 0); cb->x = cb->ml - (tb->bl + tb->pl); cb->y = cy + cb->mt - (tb->bt + tb->pt); cy += cb->mt + cb->bt + cb->pt + cb->h + cb->pb + cb->bb + cb->mb; }
    lu cap_top = cy;
    if (cap_top) { for (int r = 0; r < nr; r++) { lbox *rb = lb_box(L, rows[r].box); lbox *gb = lb_box(L, rb->parent); if (gb->type == BT_TROWGROUP) { if (r == 0 || lb_box(L, rows[r - 1].box)->parent != rb->parent) gb->y += cap_top; } else rb->y += cap_top; } }
    lu total = cap_top + grid_h;
    for (int i = 0; i < t.nbot; i++) { lbox *cb = lb_box(L, t.caption_bot[i]); lb_resolve_box(L, cb, twidth); cb->w = max0(twidth - cb->bl - cb->br - cb->pl - cb->pr - cb->ml - cb->mr); cb->spec_h = -1; lb_layout_block_bfc(L, t.caption_bot[i], twidth, cb->w, 0); cb->x = cb->ml - (tb->bl + tb->pl); cb->y = total + cb->mt - (tb->bt + tb->pt); total += cb->mt + cb->bt + cb->pt + cb->h + cb->pb + cb->bb + cb->mb; }
    tb->mt_out = cap_top; tb->mb_out = total - cap_top - grid_h;
    for (uint32_t g = tb->first; g; g = lb_box(L, g)->next) {
        lbox *gb = lb_box(L, g); if (gb->type != BT_TCOLGROUP || !gb->first) continue;
        int fi = -1, la = -1; for (uint32_t q = gb->first; q; q = lb_box(L, q)->next) { for (int i = 0; i < t.ncolbox; i++) if (t.colbox[i] == q) { if (fi < 0) fi = i; la = i; } }
        if (fi < 0) continue; lu gy = cap_top + spv, gh = grid_h - 2 * spv;
        lu x0 = ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)fi))->x, x1 = ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)la))->x + ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)la))->w;
        gb->x = x0; gb->y = gy; gb->w = x1 - x0; gb->h = gh; gb->bt = gb->bb = gb->bl = gb->br = gb->pt = gb->pb = gb->pl = gb->pr = gb->ml = gb->mr = gb->mt = gb->mb = 0;
        for (uint32_t q = gb->first; q; q = lb_box(L, q)->next) for (int i = 0; i < t.ncolbox; i++) if (t.colbox[i] == q) { lbox *qb = lb_box(L, q); tcol *tc2 = vec_at(&t.cols, sizeof(tcol), (uint32_t)i); qb->x = tc2->x - x0; qb->y = 0; qb->w = tc2->w; qb->h = gh; qb->bt = qb->bb = qb->bl = qb->br = qb->pt = qb->pb = qb->pl = qb->pr = qb->ml = qb->mr = qb->mt = qb->mb = 0; }
    }
    { lu gy = cap_top + spv, gh = grid_h - 2 * spv; int i = 0;
      while (i < t.ncolbox) {
          uint32_t cid = t.colbox[i]; lbox *cb = lb_box(L, cid); int j = i;
          if (cb->type == BT_TCOLGROUP) { while (j < t.ncolbox && t.colbox[j] == cid) j++; } else j = i + 1;
          lu x0 = ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)i))->x, x1 = ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)(j - 1)))->x + ((tcol *)vec_at(&t.cols, sizeof(tcol), (uint32_t)(j - 1)))->w;
          lbox *par = lb_box(L, cb->parent); lu px0 = 0, py0 = 0;
          if (par->type == BT_TCOLGROUP) { px0 = par->x; py0 = par->y; }
          cb->x = x0 - px0; cb->y = gy - py0; cb->w = x1 - x0; cb->h = gh; cb->bt = cb->bb = cb->bl = cb->br = cb->pt = cb->pb = cb->pl = cb->pr = cb->ml = cb->mr = cb->mt = cb->mb = 0;
          if (cb->type == BT_TCOLGROUP) {
              cb->x = x0; cb->y = gy; int k = i;
              for (uint32_t q = cb->first; q; q = lb_box(L, q)->next) { lbox *qb = lb_box(L, q); if (qb->type != BT_TCOL || k >= t.ncols) continue; tcol *tc2 = vec_at(&t.cols, sizeof(tcol), (uint32_t)k); qb->x = tc2->x - x0; qb->y = 0; qb->w = tc2->w; qb->h = gh; qb->bt = qb->bb = qb->bl = qb->br = qb->pt = qb->pb = qb->pl = qb->pr = qb->ml = qb->mr = qb->mt = qb->mb = 0; k++; }
          }
          i = j;
      } }
    tb->w = W; tb->h = total; tb->type = BT_TABLE; *out_w = W; *out_h = total;
    ts_free(&t);
}
