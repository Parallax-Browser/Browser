#include "lint.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

lu lb_resolve_len(const clen *l, lu base, lu autov) {
    if (l->t == LT_PX) return l->v;
    if (l->t == LT_PCT) return len_clamp64((int64_t)base * l->v / 6400 + l->add);
    return autov;
}
static lu hlen(const clen *l, lu cbh) {
    if (l->t == LT_PX) return l->v;
    if (l->t == LT_PCT && cbh >= 0) return len_clamp64((int64_t)cbh * l->v / 6400 + l->add);
    return -1;
}
static lu max0(lu v) { return v < 0 ? 0 : v; }
int lb_has_bfc(const lbox *b) { return (b->flags & BF_BFC) != 0; }

typedef struct { lu pos, neg; } mpair;
static void m_add(mpair *m, lu v) { if (v >= 0) { if (v > m->pos) m->pos = v; } else if (v < m->neg) m->neg = v; }
static lu m_val(const mpair *m) { return m->pos + m->neg; }
lu lb_collapse(lu a, lu b) { mpair m = { 0, 0 }; m_add(&m, a); m_add(&m, b); return m_val(&m); }

void bf_init(BF *bf, layout *L) { bf->L = L; vec_init(&bf->floats, MEM_LAYOUT); bf->min_top = LU_MIN; }
void bf_free(BF *bf) { vec_free(&bf->floats, sizeof(flt)); }
void bf_edges(const BF *bf, lu y, lu h, lu cl, lu cr, lu *left, lu *right) {
    lu l = cl, r = cr; if (h < 1) h = 1;
    for (uint32_t i = 0; i < bf->floats.len; i++) {
        const flt *f = vec_at(&bf->floats, sizeof(flt), i);
        if (f->y >= y + h || f->y + f->h <= y) continue;
        if (f->side == FL_LEFT) { if (f->x + f->w > l) l = f->x + f->w; } else if (f->x < r) r = f->x;
    }
    *left = l; *right = r;
}
lu bf_clear_y(const BF *bf, int clear) {
    lu y = LU_MIN;
    for (uint32_t i = 0; i < bf->floats.len; i++) {
        const flt *f = vec_at(&bf->floats, sizeof(flt), i);
        if ((f->side == FL_LEFT && (clear == CL_LEFT || clear == CL_BOTH)) || (f->side == FL_RIGHT && (clear == CL_RIGHT || clear == CL_BOTH)))
            if (f->y + f->h > y) y = f->y + f->h;
    }
    return y;
}
lu bf_bottom(const BF *bf) {
    lu y = LU_MIN;
    for (uint32_t i = 0; i < bf->floats.len; i++) { const flt *f = vec_at(&bf->floats, sizeof(flt), i); if (f->y + f->h > y) y = f->y + f->h; }
    return y;
}
void bf_place(BF *bf, lu cl, lu cr, lu y, lu mw, lu mh, int side, lu *ox, lu *oy) {
    if (bf->min_top != LU_MIN && y < bf->min_top) y = bf->min_top;
    for (int guard = 0; guard < 4096; guard++) {
        lu l, r; bf_edges(bf, y, mh, cl, cr, &l, &r);
        int blocked = 0; for (uint32_t i = 0; i < bf->floats.len; i++) { const flt *f = vec_at(&bf->floats, sizeof(flt), i); if (f->y < y + (mh < 1 ? 1 : mh) && f->y + f->h > y) { blocked = 1; break; } }
        if (!blocked || r - l >= mw) {
            lu x = side == FL_LEFT ? l : r - mw;
            flt *f = vec_push(&bf->floats, sizeof(flt)); if (f) { f->x = x; f->y = y; f->w = mw; f->h = mh; f->side = (uint8_t)side; }
            bf->min_top = y; *ox = x; *oy = y; return;
        }
        lu ny = LU_MIN;
        for (uint32_t i = 0; i < bf->floats.len; i++) { const flt *f = vec_at(&bf->floats, sizeof(flt), i); lu bt = f->y + f->h; if (bt > y && f->y < y + (mh < 1 ? 1 : mh) && (ny == LU_MIN || bt < ny)) ny = bt; }
        if (ny == LU_MIN) ny = y + 64;
        y = ny;
    }
    *ox = cl; *oy = y;
}

static lu bwidth(const cstyle *c, int i) { return (c->border_style[i] == B_NONE || c->border_style[i] == B_HIDDEN) ? 0 : c->border_w[i]; }
void lb_resolve_box(layout *L, lbox *b, lu cbw) {
    const cstyle *c = cs_style(L->s, b->style);
    b->bt = bwidth(c, 0); b->br = bwidth(c, 1); b->bb = bwidth(c, 2); b->bl = bwidth(c, 3);
    b->pt = max0(lb_resolve_len(&c->padding[0], cbw, 0)); b->pr = max0(lb_resolve_len(&c->padding[1], cbw, 0));
    b->pb = max0(lb_resolve_len(&c->padding[2], cbw, 0)); b->pl = max0(lb_resolve_len(&c->padding[3], cbw, 0));
    b->mt = lb_resolve_len(&c->margin[0], cbw, 0); b->mr = lb_resolve_len(&c->margin[1], cbw, 0);
    b->mb = lb_resolve_len(&c->margin[2], cbw, 0); b->ml = lb_resolve_len(&c->margin[3], cbw, 0);
    for (int i = 0; i < 4; i++) { b->bc[i] = c->border_c[i]; b->bs[i] = c->border_style[i]; }
    if (b->flags & BF_QTOP) b->mt = 0;
    if (b->flags & BF_QBOT) b->mb = 0;
    if (b->type == BT_INLINE) {  b->mt = b->mb = 0; }
}
lu lb_font_asc(const cstyle *c) { int a, d, g; font_vmetrics((int)lb_font_for(c), &a, &d, &g); lu px = (lu)(((int64_t)a * c->font_size + 1024) / 2048); return ((px + 32) / 64) * 64; }
lu lb_font_desc(const cstyle *c) { int a, d, g; font_vmetrics((int)lb_font_for(c), &a, &d, &g); lu px = (lu)(((int64_t)d * c->font_size + 1024) / 2048); return ((px + 32) / 64) * 64; }
lu lb_font_lh(const cstyle *c) { int a, d, g; font_vmetrics((int)lb_font_for(c), &a, &d, &g); lu px = (lu)(((int64_t)g * c->font_size + 1024) / 2048); return lb_font_asc(c) + lb_font_desc(c) + ((px + 32) / 64) * 64; }
lu lb_line_height(const cstyle *c) {
    if (c->line_height.t == LT_AUTO) return lb_font_lh(c);
    if (c->line_height_num) return (lu)(((int64_t)c->font_size * c->line_height.v + 2048) / 4096);
    if (c->line_height.t == LT_PCT) return (lu)((int64_t)c->font_size * c->line_height.v / 6400);
    return c->line_height.v;
}

static int attr_int(dom_document *d, uint32_t el, uint32_t a, int def) { const char *v = dom_attr_a(d, el, a); if (!v) return def; int n = atoi(v); return n > 0 ? n : def; }
static lu ctl_avg(const cstyle *c) { static const int av[3] = { 1187, 1124, 1229 }; int fam = (int)lb_font_for(c) / 2; return (lu)((((int64_t)av[fam] * c->font_size + 1024) / 2048 + 32) / 64) * 64; }
static lu ctl_max(const cstyle *c) { static const int mx[3] = { 3780, 3732, 2508 }; int fam = (int)lb_font_for(c) / 2; return (lu)((((int64_t)mx[fam] * c->font_size + 1024) / 2048 + 32) / 64) * 64; }
static int is_button_el(const layout *L, const lbox *b) { return b->node && dom_node_kind(L->d, b->node) == DOM_ELEMENT && dom_node_atom(L->d, b->node) == T_button; }
static int form_bb(const layout *L, const lbox *b) {
    if (is_button_el(L, b) || cs_style(L->s, b->style)->box_sizing) return 1;
    switch (b->rk) { case RK_INPUT_BUTTON: case RK_SELECT: case RK_BUTTON: case RK_INPUT_CHECK: case RK_INPUT_RADIO: case RK_INPUT_RANGE: case RK_INPUT_COLOR: return 1; case RK_INPUT_TEXT: case RK_TEXTAREA: case RK_ISINDEX: return L->d->quirks == 2; default: return 0; }
}
void lb_replaced_size(layout *L, uint32_t id, lu cbw, lu *w, lu *h) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style); dom_document *d = L->d;
    lu iw = -1, ih = -1; lu lh = lb_font_lh(c);
    switch (b->rk) {
    case RK_IMG: case RK_INPUT_IMAGE:
        if (b->iw > 0 && b->ih > 0) { iw = (lu)(b->iw * 64 * cs_zoom); ih = (lu)(b->ih * 64 * cs_zoom); }
        else { iw = 0; ih = 0; }
        break;
    case RK_INPUT_TEXT: case RK_ISINDEX: { int n = attr_int(d, b->node, dom_a_atom[A_size], 20); lu avg = ctl_avg(c), mx = ctl_max(c); iw = avg * n + (mx - avg); ih = lh;
        const char *ft = dom_attr_a(d, b->node, dom_a_atom[A_type]); if (ft && (ft[0] == 'f' || ft[0] == 'F') && iw < PX(240)) iw = PX(240); break; }
    case RK_INPUT_CHECK: case RK_INPUT_RADIO: iw = ih = PX(13); break;
    case RK_PROGRESS: iw = c->font_size * 10; ih = c->font_size; break;
    case RK_METER: iw = c->font_size * 5; ih = c->font_size; break;
    case RK_INPUT_RANGE: iw = PX(129); ih = PX(16); break;
    case RK_INPUT_COLOR: iw = PX(50); ih = PX(27); break;
    case RK_INPUT_BUTTON: {
        const char *v = dom_attr_a(d, b->node, dom_a_atom[A_value]); const char *t = dom_attr_a(d, b->node, dom_a_atom[A_type]);
        if (!v) v = (t && (t[0] == 'r' || t[0] == 'R')) ? "Reset" : (t && (t[0] == 'b' || t[0] == 'B')) ? "" : "Submit";
        iw = lb_text_width(c, v, (uint32_t)strlen(v)); ih = lh; break; }
    case RK_SELECT: {
        lu mw = 0; int nopt = 0, size = attr_int(d, b->node, dom_a_atom[A_size], 0); int multiple = dom_attr_a(d, b->node, dom_a_atom[A_multiple]) != 0;
        uint32_t stk[32]; int sp = 0; stk[sp++] = dom_first_child(d, b->node);
        while (sp) {
            uint32_t k = stk[--sp];
            for (; k; k = dom_next_sibling(d, k)) {
                if (dom_node_kind(d, k) != DOM_ELEMENT) continue; uint32_t tg = dom_node_atom(d, k);
                if (tg == T_optgroup) { if (sp < 31) { stk[sp++] = dom_next_sibling(d, k); stk[sp++] = dom_first_child(d, k); break; } continue; }
                if (tg != T_option) continue;
                nopt++; const char *lab = dom_attr_a(d, k, dom_a_atom[A_label]); uint32_t t = dom_first_child(d, k); const char *tx = lab ? lab : (t && dom_node_kind(d, t) == DOM_TEXT ? dom_node_text(d, t) : "");
                lu tw = lb_text_width(c, tx, (uint32_t)strlen(tx)); if (tw > mw) mw = tw;
            }
        }
        iw = mw + (multiple || size > 1 ? PX(4) : PX(20)); if (!nopt) iw = PX(24);
        int rows = size > 1 ? size : multiple ? 4 : 1; ih = rows == 1 ? lh : (lu)rows * (lh + PX(2)) - PX(2); break; }
    case RK_TEXTAREA: { int cols = attr_int(d, b->node, dom_a_atom[A_cols], 20), rows = attr_int(d, b->node, dom_a_atom[A_rows], 2); iw = ctl_avg(c) * cols + PX(15); ih = lh * rows; break; }
    case RK_CANVAS: iw = (lu)(b->iw * 64 * cs_zoom); ih = (lu)(b->ih * 64 * cs_zoom); break;
    case RK_VIDEO: iw = b->iw > 0 ? (lu)(b->iw * 64 * cs_zoom) : PX(300); ih = b->ih > 0 ? (lu)(b->ih * 64 * cs_zoom) : PX(150); break;
    case RK_AUDIO: iw = PX(300); ih = PX(32); break;
    case RK_IFRAME: case RK_EMBED: case RK_OBJECT: case RK_FRAME: iw = PX(300); ih = PX(150); break;
    default: iw = 0; ih = 0; break;
    }
    int indef = cbw < 0;
    lu sw = indef && c->width.t == LT_PCT ? -1 : lb_resolve_len(&c->width, cbw, -1), sh = c->height.t == LT_PCT ? b->spec_h : hlen(&c->height, -1);
    if (form_bb(L, b)) { if (sw >= 0) sw = max0(sw - b->bl - b->br - b->pl - b->pr); if (sh >= 0) sh = max0(sh - b->bt - b->bb - b->pt - b->pb); }
    lu rw = sw, rh = sh;
    if (rw < 0 && rh < 0) { rw = iw; rh = ih; }
    else if (rw < 0) rw = (ih > 0 && iw >= 0 && (b->rk == RK_IMG || b->rk == RK_INPUT_IMAGE || b->rk == RK_VIDEO || b->rk == RK_CANVAS)) ? (lu)((int64_t)rh * iw / ih) : iw;
    else if (rh < 0) rh = (iw > 0 && ih >= 0 && (b->rk == RK_IMG || b->rk == RK_INPUT_IMAGE || b->rk == RK_VIDEO || b->rk == RK_CANVAS)) ? (lu)((int64_t)rw * ih / iw) : ih;
    lu minw = lb_resolve_len(&c->min_w, indef ? 0 : cbw, 0), maxw = c->max_w.t == LT_NONE || (indef && c->max_w.t == LT_PCT) ? -1 : lb_resolve_len(&c->max_w, cbw, -1);
    if (maxw >= 0 && rw > maxw) { if (c->height.t == LT_AUTO && rw > 0) rh = (lu)((int64_t)rh * maxw / rw); rw = maxw; }
    if (rw < minw) { if (c->height.t == LT_AUTO && rw > 0) rh = (lu)((int64_t)rh * minw / rw); rw = minw; }
    lu minh = lb_resolve_len(&c->min_h, 0, 0), maxh = c->max_h.t == LT_NONE || c->max_h.t == LT_PCT ? -1 : c->max_h.v;
    if (maxh >= 0 && rh > maxh) rh = maxh; if (rh < minh) rh = minh;
    *w = max0(rw); *h = max0(rh);
}

static void translate(lbox *b, const cstyle *c) {
    if (c->tx.v || c->tx.add) b->dx += lb_resolve_len(&c->tx, b->w + b->pl + b->pr + b->bl + b->br, 0);
    if (c->ty.v || c->ty.add) b->dy += lb_resolve_len(&c->ty, b->h + b->pt + b->pb + b->bt + b->bb, 0);
}
void lb_rel_offset(layout *L, lbox *b, lu cbw, lu cbh) {
    const cstyle *c = cs_style(L->s, b->style); b->dx = b->dy = 0;
    translate(b, c);
    if (c->sticky) L->has_sticky = 1;
    if (c->position != POS_RELATIVE || c->sticky) return;
    if (c->off[3].t != LT_AUTO) b->dx += lb_resolve_len(&c->off[3], cbw, 0); else if (c->off[1].t != LT_AUTO) b->dx -= lb_resolve_len(&c->off[1], cbw, 0);
    if (c->off[0].t != LT_AUTO) b->dy += lb_resolve_len(&c->off[0], cbh < 0 ? 0 : cbh, 0); else if (c->off[2].t != LT_AUTO) b->dy -= lb_resolve_len(&c->off[2], cbh < 0 ? 0 : cbh, 0);
}
void lb_to_anc(layout *L, uint32_t box, uint32_t anc, lu *x, lu *y) {
    lbox *b = lb_box(L, box); lu ax = b->x, ay = b->y; uint32_t p = b->parent;
    for (int g = 0; p && p != anc && g < 1000; g++) {
        lbox *pb = lb_box(L, p);
        if (pb->type != BT_INLINE) { ax += pb->x + pb->bl + pb->pl + pb->dx; ay += pb->y + pb->bt + pb->pt + pb->dy; }
        p = pb->parent;
    }
    *x = ax; *y = ay;
}

void lb_layout_atomic(layout *L, uint32_t id, lu cbw, int shrink);

static lu stick(lu pos, lu size, lu view, lu view_size, const clen *start, const clen *end, lu lo, lu hi) {
    lu d = 0;
    if (end->t != LT_AUTO) { lu lim = view + view_size - lb_resolve_len(end, view_size, 0); if (pos + size > lim) { d = lim - (pos + size); if (pos + d < lo) d = lo - pos < 0 ? lo - pos : 0; } }
    if (start->t != LT_AUTO) { lu lim = view + lb_resolve_len(start, view_size, 0); if (pos + d < lim) { d = lim - pos; if (pos + size + d > hi) d = hi - (pos + size) > 0 ? hi - (pos + size) : 0; } }
    return d;
}
int lb_sticky(layout *L, lu sx, lu sy) {
    if (!L->has_sticky) return 0; int moved = 0; lbox *root = lb_box(L, L->root);
    for (uint32_t id = root->first; id; ) {
        lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
        if (c->sticky && b->type != BT_INLINE && b->type != BT_TEXT) {
            lu odx = b->dx, ody = b->dy, ax, ay, px, py; b->dx = b->dy = 0; translate(b, c);
            uint32_t cbid = b->parent; int table = b->type == BT_TCELL || b->type == BT_TROW || b->type == BT_TROWGROUP;
            while (cbid != L->root && (table ? lb_box(L, cbid)->type != BT_TABLE : lb_box(L, cbid)->type == BT_INLINE)) cbid = lb_box(L, cbid)->parent;
            lbox *cb = lb_box(L, cbid);
            lb_to_anc(L, id, L->root, &ax, &ay); ax += root->x + root->bl + root->pl; ay += root->y + root->bt + root->pt;
            if (cbid == L->root) { px = root->x + root->bl + root->pl; py = root->y + root->bt + root->pt; }
            else { lb_to_anc(L, cbid, L->root, &px, &py); px += root->x + root->bl + root->pl + cb->dx + cb->bl + cb->pl; py += root->y + root->bt + root->pt + cb->dy + cb->bt + cb->pt; }
            lu w = b->bl + b->pl + b->w + b->pr + b->br, h = b->bt + b->pt + b->h + b->pb + b->bb;
            b->dx += stick(ax, w, sx, L->vw, &c->off[3], &c->off[1], px, px + cb->w);
            b->dy += stick(ay, h, sy, L->vh, &c->off[0], &c->off[2], py, py + cb->h);
            if (b->dx != odx || b->dy != ody) moved = 1;
        }
        if (b->first) { id = b->first; continue; }
        while (id && id != L->root && !lb_box(L, id)->next) id = lb_box(L, id)->parent;
        id = id && id != L->root ? lb_box(L, id)->next : 0;
    }
    if (moved) { free(L->ext); L->ext = 0; L->next = 0; }
    return moved;
}

void lb_do_abs(layout *L, uint32_t cbid) {
    lbox *cb = lb_box(L, cbid); lu pw, ph;
    if (cb->flags & BF_ROOT) { pw = L->vw; ph = L->vh; } else { pw = cb->w + cb->pl + cb->pr; ph = cb->h + cb->pt + cb->pb; }
    for (uint32_t id = cb->abs_first; id; id = lb_box(L, id)->abs_next) {
        lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
        lu cw = pw, ch = ph; int fixed = c->position == POS_FIXED; if (fixed) { cw = L->vw; ch = L->vh; }
        lb_resolve_box(L, b, cw);
        int ml_auto = c->margin[3].t == LT_AUTO, mr_auto = c->margin[1].t == LT_AUTO, mt_auto = c->margin[0].t == LT_AUTO, mb_auto = c->margin[2].t == LT_AUTO;
        int has_l = c->off[3].t != LT_AUTO, has_r = c->off[1].t != LT_AUTO, has_t = c->off[0].t != LT_AUTO, has_b = c->off[2].t != LT_AUTO;
        lu left = lb_resolve_len(&c->off[3], cw, 0), right = lb_resolve_len(&c->off[1], cw, 0), top = hlen(&c->off[0], ch), bottom = hlen(&c->off[2], ch);
        lu sx = 0, sy = 0; lbox *an = b->owner ? lb_box(L, b->owner) : 0;
        if (an) { lb_to_anc(L, b->owner, cbid, &sx, &sy); if (!(cb->flags & BF_ROOT)) { sx += cb->pl; sy += cb->pt; } }
        lu w = -1, h = -1; lu mnw = 0;
        if (b->type == BT_REPLACED) { lu rw, rh; if (c->height.t == LT_PCT) b->spec_h = hlen(&c->height, ch); lb_replaced_size(L, id, cw, &rw, &rh); w = rw; h = rh; }
        else if (b->type == BT_TABLE) {
            lu avail = c->width.t != LT_AUTO ? cw : cw - (has_l ? left : has_r ? 0 : sx) - (has_r ? right : 0);
            lb_layout_table(L, id, avail, &w, &h, 1);
        }
        else {
            w = lb_resolve_len(&c->width, cw, -1); if (c->height.t != LT_AUTO) h = hlen(&c->height, ch);
            else if (has_t && has_b) { h = max0(ch - top - bottom - b->bt - b->bb - b->pt - b->pb - (mt_auto ? 0 : b->mt) - (mb_auto ? 0 : b->mb)); if (c->box_sizing) h += b->bt + b->bb + b->pt + b->pb; }
        }
        lu hb = b->bl + b->br + b->pl + b->pr, vb = b->bt + b->bb + b->pt + b->pb; (void)mnw;
        int bsz = c->box_sizing && b->type != BT_REPLACED && b->type != BT_TABLE;
        if (bsz) { if (w >= 0) w = max0(w - hb); if (h >= 0) h = max0(h - vb); }
        if (w < 0) {
            if (has_l && has_r) { w = cw - left - right - hb - (ml_auto ? 0 : b->ml) - (mr_auto ? 0 : b->mr); if (w < 0) w = 0; }
            else { lu mn, mx; lb_intrinsic(L, id, &mn, &mx); lu avail = cw - (has_l ? left : sx) - (has_r ? right : 0) - hb - b->ml - b->mr; if (!has_l && !has_r) avail = cw - sx - hb - b->ml - b->mr; w = mx < avail ? mx : (mn > avail ? mn : avail); if (w < 0) w = 0; }
        }
        { lu maxw = c->max_w.t == LT_NONE ? -1 : lb_resolve_len(&c->max_w, cw, -1), minw = lb_resolve_len(&c->min_w, cw, 0); if (bsz) { if (maxw >= 0) maxw = max0(maxw - hb); minw = max0(minw - hb); } if (maxw >= 0 && w > maxw) w = maxw; if (w < minw) w = minw; }
        b->w = w;
        if (b->type != BT_REPLACED && b->type != BT_TABLE) { b->spec_h = h; lb_layout_block_bfc(L, id, cw, w, 0); if (h >= 0) b->h = h; h = b->h; } else b->h = h;
        { lu minh = lb_resolve_len(&c->min_h, ch, 0), maxh = c->max_h.t == LT_NONE ? -1 : hlen(&c->max_h, ch); if (bsz) { if (maxh >= 0) maxh = max0(maxh - vb); minh = max0(minh - vb); } if (maxh >= 0 && b->h > maxh) b->h = maxh; if (b->h < minh) b->h = minh; h = b->h; }
        lu x;
        if (has_l && has_r) {
            lu rest = cw - left - right - hb - w;
            if (ml_auto && mr_auto) { if (rest >= 0) { b->ml = b->mr = rest / 2; } else { b->ml = 0; b->mr = rest; } }
            else if (ml_auto) b->ml = rest - b->mr; else if (mr_auto) b->mr = rest - b->ml; else b->mr = rest - b->ml;
            x = left + b->ml;
        } else if (has_l) x = left + b->ml; else if (has_r) x = cw - right - b->mr - w - hb;
        else x = an ? sx + b->ml : b->ml;
        lu y;
        if (has_t && has_b) {
            lu rest = ch - top - bottom - vb - h;
            if (mt_auto && mb_auto) { b->mt = b->mb = rest / 2; } else if (mt_auto) b->mt = rest - b->mb; else if (mb_auto) b->mb = rest - b->mt;
            y = top + b->mt;
        } else if (has_t) y = top + b->mt; else if (has_b) y = ch - bottom - b->mb - h - vb;
        else y = an ? sy + b->mt : b->mt;
        b->x = x; b->y = y; b->flags |= BF_PLACED; b->dx = b->dy = 0; translate(b, c);
        if (b->abs_first) lb_do_abs(L, id);
    }
}

void lb_child_intr(layout *L, uint32_t id, lu *mn, lu *mx) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    lb_resolve_box(L, b, 0);
    lu extra = b->pl + b->pr + b->bl + b->br + (c->margin[3].t == LT_PX ? b->ml : 0) + (c->margin[1].t == LT_PX ? b->mr : 0);
    if (c->padding[1].t == LT_PCT || c->padding[3].t == LT_PCT) extra -= 0;
    lu a, bb;
    if (c->width.t == LT_PX) { a = bb = c->width.v; if (form_bb(L, b)) a = bb = max0(a - b->bl - b->br - b->pl - b->pr); }
    else if (b->type == BT_REPLACED) { lu h; lb_replaced_size(L, id, -1, &bb, &h); a = c->width.t == LT_PCT || c->max_w.t == LT_PCT ? 0 : bb; }
    else lb_intrinsic(L, id, &a, &bb);
    if (c->max_w.t == LT_PX) { if (a > c->max_w.v) a = c->max_w.v; if (bb > c->max_w.v) bb = c->max_w.v; }
    if (c->min_w.t == LT_PX) { if (a < c->min_w.v) a = c->min_w.v; if (bb < c->min_w.v) bb = c->min_w.v; }
    if (c->width.t == LT_PCT) a = 0;
    *mn = a + extra; *mx = bb + extra;
}
void lb_intrinsic(layout *L, uint32_t id, lu *minw, lu *maxw) {
    lbox *b = lb_box(L, id);
    if (b->flags & BF_INTR) { *minw = b->min_w; *maxw = b->max_w; return; }
    lu mn = 0, mx = 0;
    if (b->type == BT_REPLACED) { const cstyle *c = cs_style(L->s, b->style); lu w, h; lb_replaced_size(L, id, -1, &w, &h); mx = w; mn = c->width.t == LT_PCT || c->max_w.t == LT_PCT ? 0 : w; }
    else if (b->type == BT_TABLE) lb_table_intrinsic(L, id, &mn, &mx);
    else if (lb_is_flex_or_grid(cs_style(L->s, b->style))) lb_flex_intrinsic(L, id, &mn, &mx);
    else {
        int inl = 0; for (uint32_t k = b->first; k; k = lb_box(L, k)->next) { lbox *kb = lb_box(L, k); if ((kb->flags & BF_INLINE_LEVEL) && !(kb->flags & (BF_FLOAT | BF_ABS))) inl = 1; }
        if (inl) lb_inline_measure(L, id, &mn, &mx);
        lu fsum = 0;
        for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
            lbox *kb = lb_box(L, k); if (kb->type == BT_ABSPOS_ANCHOR || (kb->flags & BF_ABS)) continue;
            if (kb->type == BT_MARKER || kb->type == BT_TEXT || (!(kb->flags & BF_FLOAT) && (kb->flags & BF_INLINE_LEVEL))) continue;
            lu a, c2; lb_child_intr(L, k, &a, &c2);
            if (kb->flags & BF_FLOAT) { fsum += c2; if (a > mn) mn = a; continue; }
            if (a > mn) mn = a; if (c2 > mx) mx = c2;
        }
        if (fsum > mx) mx = fsum;
    }
    b->min_w = mn; b->max_w = mx; b->flags |= BF_INTR; *minw = mn; *maxw = mx;
}

static void block_width(layout *L, lbox *b, lu cbw, lu avail_l, lu avail_r) {
    const cstyle *c = cs_style(L->s, b->style); (void)avail_l; (void)avail_r;
    lb_resolve_box(L, b, cbw);
    int ml_auto = c->margin[3].t == LT_AUTO, mr_auto = c->margin[1].t == LT_AUTO;
    lu hb = b->bl + b->br + b->pl + b->pr;
    lu w = lb_resolve_len(&c->width, cbw, -1); int spec = w >= 0;
    lu maxw = c->max_w.t == LT_NONE ? -1 : lb_resolve_len(&c->max_w, cbw, -1), minw = lb_resolve_len(&c->min_w, cbw, 0);
    lu uw = spec ? w : cbw - hb - (ml_auto ? 0 : b->ml) - (mr_auto ? 0 : b->mr);
    if (c->box_sizing) { if (spec) uw = max0(uw - hb); if (maxw >= 0) maxw = max0(maxw - hb); minw = max0(minw - hb); }
    if (maxw >= 0 && uw > maxw) { uw = maxw; spec = 1; }
    if (uw < minw) { uw = minw; spec = 1; }
    b->w = max0(uw);
    lu rest = cbw - b->w - hb;
    if (!spec && !ml_auto && !mr_auto) { b->mr = rest - b->ml; return; }
    if (ml_auto && mr_auto) { if (rest >= 0) { b->ml = rest / 2; b->mr = rest - b->ml; } else { b->ml = 0; b->mr = rest; } }
    else if (ml_auto) b->ml = rest - b->mr; else if (mr_auto) b->mr = rest - b->ml; else b->mr = rest - b->ml;
    if (b->ml < 0 && ml_auto) b->ml = 0;
}
static lu aspect_h(const lbox *b, const cstyle *c, lu cbh) {
    if (!c->aspect || c->height.t != LT_AUTO || b->type == BT_REPLACED || b->type == BT_TCELL || b->type == BT_TABLE) return -1;
    lu hb = c->box_sizing ? b->bl + b->br + b->pl + b->pr : 0, vb = c->box_sizing ? b->bt + b->bb + b->pt + b->pb : 0;
    lu h = len_clamp64((int64_t)(b->w + hb) * 1000 / c->aspect);
    lu mx = hlen(&c->max_h, cbh), mn = hlen(&c->min_h, cbh); if (mx >= 0 && h > mx) h = mx; if (mn > h) h = mn;
    return max0(h - vb);
}
static void apply_height(layout *L, lbox *b, lu content_h, lu cbh) {
    const cstyle *c = cs_style(L->s, b->style); lu h = hlen(&c->height, cbh), ah = aspect_h(b, c, cbh); if (ah >= 0) { b->h = c->overflow == 0 && content_h > ah ? content_h : ah; return; } if (h < 0 || (b->type == BT_REPLACED)) h = content_h; else if (b->type == BT_TCELL) { if (L->d->quirks == 2) h -= b->pt + b->pb + b->bt + b->bb; h = content_h > h ? content_h : h; }
    lu minh = c->min_h.t == LT_PCT ? (cbh >= 0 ? (lu)((int64_t)cbh * c->min_h.v / 6400) + c->min_h.add : 0) : c->min_h.v; if (c->min_h.t == LT_AUTO) minh = 0;
    lu maxh = c->max_h.t == LT_NONE || c->max_h.t == LT_AUTO ? -1 : (c->max_h.t == LT_PCT ? (cbh >= 0 ? (lu)((int64_t)cbh * c->max_h.v / 6400) + c->max_h.add : -1) : c->max_h.v);
    if (c->box_sizing && b->type != BT_REPLACED && b->type != BT_TCELL) { lu vb = b->bt + b->bb + b->pt + b->pb; if (hlen(&c->height, cbh) >= 0) h = max0(h - vb); if (maxh >= 0) maxh = max0(maxh - vb); minh = max0(minh - vb); }
    if (maxh >= 0 && h > maxh) h = maxh; if (h < minh) h = minh; b->h = max0(h);
}

static int sep_top(const lbox *b) { return b->bt || b->pt || (b->flags & BF_BFC); }
static int sep_bottom(const lbox *b, const cstyle *c, lu cbh) { return b->bb || b->pb || (b->flags & BF_BFC) || hlen(&c->height, cbh) >= 0 || (c->min_h.t == LT_PX && c->min_h.v > 0); }
static int in_flow_block(layout *L, lbox *k) {
    (void)L; if (k->flags & (BF_FLOAT | BF_ABS)) return 0; if (k->type == BT_ABSPOS_ANCHOR) return 0; if (k->type == BT_MARKER && !(k->flags & BF_MARKER_INSIDE)) return 0;
    return 1;
}
static int is_block_children(layout *L, lbox *b) {
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) { lbox *kb = lb_box(L, k); if (!in_flow_block(L, kb)) continue; if (kb->flags & BF_INLINE_LEVEL) return 0; return 1; }
    return 1;
}
static void top_chain(layout *L, uint32_t id, lu cbw, mpair *m, int depth) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    lb_resolve_box(L, b, cbw); m_add(m, b->mt);
    if (depth > 64 || sep_top(b) || !is_block_children(L, b) || b->type == BT_TABLE || b->type == BT_REPLACED || b->type == BT_TCELL) return;
    (void)c;
    lu inner = lb_resolve_len(&cs_style(L->s, b->style)->width, cbw, -1); if (inner < 0) inner = cbw - b->bl - b->br - b->pl - b->pr - b->ml - b->mr; if (inner < 0) inner = 0;
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); if (!in_flow_block(L, kb)) continue; if (kb->type != BT_BLOCK && kb->type != BT_TABLE) return;
        const cstyle *kc = cs_style(L->s, kb->style); if (kc->clear != CL_NONE) return;
        top_chain(L, k, inner, m, depth + 1); return;
    }
}

typedef struct { lu y; mpair pend; int first; uint32_t first_in; } bst;

static lu layout_children(BF *bf, uint32_t id, lu ox, lu oy, int skip_first_top, lu *mb_out, int collapse_bottom);

void lb_layout_block_bfc(layout *L, uint32_t id, lu cbw, lu forced_w, int shrink) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style); (void)shrink; (void)c;
    if (forced_w >= 0) b->w = forced_w;
    BF bf; bf_init(&bf, L); lu mbo = 0;
    lu ch = layout_children(&bf, id, 0, 0, 0, &mbo, 0);
    lu fb = bf_bottom(&bf); if (fb != LU_MIN && fb > ch) ch = fb;
    bf_free(&bf);
    apply_height(L, b, ch, b->parent && b->type != BT_TCELL ? lb_box(L, b->parent)->spec_h : -1);
    (void)cbw;
}

void lb_layout_atomic(layout *L, uint32_t id, lu cbw, int shrink) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    lb_resolve_box(L, b, cbw);
    if (b->type == BT_REPLACED) {
        b->spec_h = c->height.t == LT_PCT ? hlen(&c->height, b->parent ? lb_box(L, b->parent)->spec_h : -1) : -1;
        lu w, h; lb_replaced_size(L, id, cbw, &w, &h); b->w = w; b->h = h; b->base = LU_MIN;
        if (b->rk == RK_INPUT_TEXT || b->rk == RK_INPUT_BUTTON || b->rk == RK_ISINDEX || (b->rk == RK_SELECT && h <= 2 * lb_font_lh(c))) {
            lu a = lb_font_asc(c), d = lb_font_desc(c), lh = lb_line_height(c); lu half = (lh - (a + d)) / 2; half = (half / 64) * 64; b->base = b->bt + b->pt + a + half;
        }
        if (b->rk == RK_INPUT_CHECK || b->rk == RK_INPUT_RADIO) b->base = b->bt + b->pt + h + b->pb + b->bb;
        return;
    }
    if (b->type == BT_TABLE) { lu w, h; lb_layout_table(L, id, cbw, &w, &h, shrink); b->w = w; b->h = h; b->base = LU_MIN; return; }
    lu w = lb_resolve_len(&c->width, cbw, -1);
    if (w < 0) { lu mn, mx; lb_intrinsic(L, id, &mn, &mx); lu avail = cbw - b->ml - b->mr - b->bl - b->br - b->pl - b->pr; w = mx < avail ? mx : (mn > avail ? mn : avail); if (w < 0) w = 0; }
    { lu maxw = c->max_w.t == LT_NONE ? -1 : lb_resolve_len(&c->max_w, cbw, -1), minw = lb_resolve_len(&c->min_w, cbw, 0); if (maxw >= 0 && w > maxw) w = maxw; if (w < minw) w = minw; }
    b->spec_h = hlen(&c->height, b->parent ? lb_box(L, b->parent)->spec_h : -1);
    if (is_button_el(L, b) || c->box_sizing) { if (c->width.t != LT_AUTO) w = max0(w - b->bl - b->br - b->pl - b->pr); if (b->spec_h >= 0) b->spec_h = max0(b->spec_h - b->bt - b->bb - b->pt - b->pb); }
    b->w = w;
    { lu ah = aspect_h(b, c, -1); if (ah >= 0) b->spec_h = ah; }
    lb_layout_block_bfc(L, id, cbw, w, 0);
}

void lb_place_float(BF *bf, uint32_t fid, lu ox, lu oy, lu cbw, lu cur_y) {
    layout *L = bf->L; lbox *f = lb_box(L, fid); const cstyle *c = cs_style(L->s, f->style);
    lb_layout_atomic(L, fid, cbw, 1);
    lu mw = f->ml + f->bl + f->pl + f->w + f->pr + f->br + f->mr, mh = f->mt + f->bt + f->pt + f->h + f->pb + f->bb + f->mb;
    lu y = oy + cur_y;
    if (c->clear != CL_NONE) { lu cy = bf_clear_y(bf, c->clear); if (cy != LU_MIN && cy > y) y = cy; }
    lu px, py; bf_place(bf, ox, ox + cbw, y, mw, mh, c->floatp, &px, &py);
    f->x = px - ox + f->ml; f->y = py - oy + f->mt; f->flags |= BF_PLACED;
    lb_rel_offset(L, f, cbw, -1);
    if (f->abs_first) lb_do_abs(L, fid);
}

static void place_marker(layout *L, lbox *b) {
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); if (kb->type != BT_MARKER || (kb->flags & BF_MARKER_INSIDE)) continue;
        const cstyle *mc = cs_style(L->s, kb->style); lu fs = mc->font_size;
        lu w = kb->text_len ? lb_text_width(mc, lb_text(L, kb), kb->text_len) : (lu)((int64_t)fs * 3 / 4 + fs / 4);
        kb->w = w; kb->h = lb_font_lh(mc); kb->x = -w; kb->y = 0; kb->base = LU_MIN;
        lu fy = 0; int found = 0;
        if (b->frag_n) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first); fy = f->y + (f->base - f->y) - lb_font_asc(mc); found = 1; }
        for (uint32_t q = b->first; q && !found; q = lb_box(L, q)->next) {
            lbox *qb = lb_box(L, q); if (qb->type == BT_MARKER || qb->type == BT_ABSPOS_ANCHOR || (qb->flags & (BF_FLOAT | BF_ABS))) continue;
            if (qb->frag_n) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), qb->frag_first); fy = f->y + (f->base - f->y) - lb_font_asc(mc); found = 1; }
            else if (qb->first) { lbox *g = lb_box(L, qb->first); if (g && g->frag_n) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), g->frag_first); fy = qb->y + qb->bt + qb->pt + g->y + (f->base - f->y) - lb_font_asc(mc) + (g->bt + g->pt) ; found = 1; } }
            break;
        }
        kb->y = fy;
    }
}
static void finish_child(layout *L, lbox *k, lu cbw, lu cbh) { lb_rel_offset(L, k, cbw, cbh); }

static lu layout_children(BF *bf, uint32_t id, lu ox, lu oy, int skip_first_top, lu *mb_out, int collapse_bottom) {
    layout *L = bf->L; lbox *b = lb_box(L, id); const cstyle *bc = cs_style(L->s, b->style);
    lu cw = b->w; lu y = 0; mpair pend = { 0, 0 }; int first = 1; *mb_out = 0;
    lu cbh = b->spec_h;
    if (lb_is_flex_or_grid(bc) && b->type != BT_TABLE) return lb_flex_grid(L, id);
    if (!is_block_children(L, b)) {
        lu ch = 0; lb_inline_inner(bf, id, ox, oy, cw, &ch); place_marker(L, lb_box(L, id)); return ch;
    }
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k);
        if (kb->type == BT_ABSPOS_ANCHOR) { kb->x = 0; kb->y = y + m_val(&pend); continue; }
        if (kb->flags & BF_FLOAT) { lb_place_float(bf, k, ox, oy, cw, y + m_val(&pend)); continue; }
        if (kb->flags & BF_ABS) continue;
        if (kb->type == BT_MARKER) continue;
        const cstyle *kc = cs_style(L->s, kb->style);
        kb->spec_h = -1;
        if (kc->height.t == LT_PX || (kc->height.t == LT_PCT && cbh >= 0)) kb->spec_h = hlen(&kc->height, cbh);
        if (kb->type == BT_TEXT) continue;
        lu x = 0;
        int isbfc = (kb->flags & BF_BFC) != 0;
        mpair chain = { 0, 0 };
        if (kb->type == BT_BLOCK || kb->type == BT_TABLE || kb->type == BT_REPLACED || kb->type == BT_ATOMIC) top_chain(L, k, cw, &chain, 0); else { lb_resolve_box(L, kb, cw); m_add(&chain, kb->mt); }
        if (kb->type == BT_REPLACED) { lb_resolve_box(L, kb, cw); lu rw, rh; lb_replaced_size(L, k, cw, &rw, &rh); kb->w = rw; kb->h = rh;
            int ml_auto = kc->margin[3].t == LT_AUTO, mr_auto = kc->margin[1].t == LT_AUTO; lu rest = cw - rw - kb->bl - kb->br - kb->pl - kb->pr;
            if (ml_auto && mr_auto) { kb->ml = rest > 0 ? rest / 2 : 0; kb->mr = rest > 0 ? rest - kb->ml : 0; } else if (ml_auto) kb->ml = rest - kb->mr > 0 ? rest - kb->mr : 0; }
        else if (kb->type == BT_TABLE) { lb_resolve_box(L, kb, cw); lu tw, th; lb_layout_table(L, k, cw, &tw, &th, 1); kb->w = tw; kb->h = th;
            lu rest = cw - tw - kb->ml - kb->mr; int ml_auto = kc->margin[3].t == LT_AUTO, mr_auto = kc->margin[1].t == LT_AUTO;
            if (ml_auto && mr_auto) { kb->ml = rest > 0 ? rest / 2 : 0; kb->mr = rest > 0 ? rest - kb->ml : 0; } else if (ml_auto) kb->ml = rest > 0 ? rest : 0; }
        else block_width(L, kb, cw, 0, 0);
        mpair mm = pend; for (int i = 0; i < 2; i++) { lu v = i == 0 ? chain.pos : chain.neg; m_add(&mm, v); }
        lu ytop = y + m_val(&mm);
        if (first && skip_first_top) ytop = y;
        int cleared = 0;
        if (kc->clear != CL_NONE) { lu cy = bf_clear_y(bf, kc->clear); if (cy != LU_MIN && cy - oy > ytop) { ytop = cy - oy; cleared = 1; } }
        if (isbfc && kb->type != BT_TABLE && kb->type != BT_REPLACED) {
            if (bf->floats.len) {
                lu l, r; bf_edges(bf, oy + ytop, 1, ox, ox + cw, &l, &r);
                if (kc->width.t == LT_AUTO) {
                    kb->w = max0(r - l - kb->ml - kb->mr - kb->bl - kb->br - kb->pl - kb->pr); x = l - ox;
                } else {
                    lu need = lb_resolve_len(&kc->margin[3], cw, 0) + lb_resolve_len(&kc->margin[1], cw, 0) + kb->bl + kb->br + kb->pl + kb->pr + kb->w;
                    for (int g = 0; g < 256 && r - l < need && bf->floats.len; g++) { lu nb = LU_MIN; for (uint32_t i = 0; i < bf->floats.len; i++) { const flt *f = vec_at(&bf->floats, sizeof(flt), i); lu fb = f->y + f->h; if (fb > oy + ytop && (nb == LU_MIN || fb < nb)) nb = fb; } if (nb == LU_MIN) break; ytop = nb - oy; bf_edges(bf, oy + ytop, 1, ox, ox + cw, &l, &r); }
                    x = l - ox;
                }
            }
        }
        if (kb->type == BT_TABLE && bf->floats.len) {
            lu l, r; bf_edges(bf, oy + ytop, 1, ox, ox + cw, &l, &r); lu extra = kb->bl + kb->br + kb->pl + kb->pr + lb_resolve_len(&kc->margin[3], cw, 0) + lb_resolve_len(&kc->margin[1], cw, 0);
            if (r - l < cw && kb->w + extra > r - l && kc->width.t == LT_AUTO && r - l > extra) { lu tw, th; lb_layout_table(L, k, r - l, &tw, &th, 1); kb->w = tw; kb->h = th; }
            for (int g = 0; g < 256 && r - l < cw && kb->w + extra > r - l; g++) { lu nb = LU_MIN; for (uint32_t i = 0; i < bf->floats.len; i++) { const flt *f = vec_at(&bf->floats, sizeof(flt), i); lu fb = f->y + f->h; if (fb > oy + ytop && (nb == LU_MIN || fb < nb)) nb = fb; } if (nb == LU_MIN) break; ytop = nb - oy; bf_edges(bf, oy + ytop, 1, ox, ox + cw, &l, &r); lu tw, th; lb_layout_table(L, k, r - l, &tw, &th, 1); kb->w = tw; kb->h = th; }
            x = l - ox;
        }
        if (bc->text_align == TA_WCENTER && (kb->type == BT_TABLE || kb->type == BT_BLOCK || kb->type == BT_REPLACED) && !(kb->flags & BF_FLOAT) && kc->margin[3].t != LT_AUTO) { lu rest = cw - (kb->ml + kb->bl + kb->pl + kb->w + kb->pr + kb->br + kb->mr); if (rest > 0 && (kb->type == BT_TABLE || kc->width.t != LT_AUTO || kb->type == BT_REPLACED)) x += rest / 2; }
        kb->x = x + kb->ml; kb->y = ytop;
        { lu ah = aspect_h(kb, kc, cbh); if (ah >= 0) kb->spec_h = ah; }
        if (kb->type == BT_REPLACED || kb->type == BT_TABLE) {
        } else if (kb->type == BT_BLOCK || kb->type == BT_ATOMIC || kb->type == BT_TCAPTION) {
            lu inner_ox = ox + kb->x + kb->bl + kb->pl, inner_oy = oy + ytop + kb->bt + kb->pt;
            lu ch; lu kmb = 0;
            int collapse_in = !sep_top(kb) && is_block_children(L, kb);
            int csb = !sep_bottom(kb, kc, cbh) && is_block_children(L, kb);
            if (isbfc) {
                lu cw2 = kb->w; (void)cw2; BF sub; bf_init(&sub, L); ch = layout_children(&sub, k, 0, 0, 0, &kmb, 0); lu fb = bf_bottom(&sub); if (fb != LU_MIN && fb > ch) ch = fb; bf_free(&sub); kmb = 0;
            } else ch = layout_children(bf, k, inner_ox, inner_oy, collapse_in, &kmb, csb);
            apply_height(L, kb, ch, cbh);
            if (!isbfc && csb) { kb->mb_out = kmb; } else kb->mb_out = 0;
            if (!isbfc && csb && hlen(&kc->height, cbh) < 0) {} else kb->mb_out = 0;
        }
        if (kb->type == BT_BLOCK && kb->abs_first) lb_do_abs(L, k);
        else if (kb->abs_first) lb_do_abs(L, k);
        finish_child(L, kb, cw, cbh);
        int empty = !cleared && kb->h == 0 && !sep_top(kb) && !(kb->bb || kb->pb) && kb->type == BT_BLOCK && (kc->height.t == LT_AUTO || (kc->height.t == LT_PCT && cbh < 0)) && !(kc->min_h.t == LT_PX && kc->min_h.v > 0) && !isbfc && (!kb->first || is_block_children(L, kb));
        if (empty) {
            m_add(&pend, chain.pos); m_add(&pend, chain.neg); if (kb->mb_out) m_add(&pend, kb->mb_out); lu mbv = kb->mb; kb->y = y + m_val(&pend); m_add(&pend, mbv);
        } else {
            lu bottom = kb->y + kb->bt + kb->pt + kb->h + kb->pb + kb->bb;
            y = bottom; pend.pos = pend.neg = 0; m_add(&pend, kb->mb); if (kb->mb_out) { mpair t = { 0, 0 }; m_add(&t, kb->mb); m_add(&t, kb->mb_out); pend = t; }
        }
        first = 0;
    }
    lu total = y;
    if (collapse_bottom) { *mb_out = m_val(&pend); }
    else total = y + m_val(&pend);
    (void)bc;
    place_marker(L, b);
    return total;
}

static void extent(layout *L, uint32_t id, lu ox, lu oy, lu *mx, lu *my) {
    lbox *b = lb_box(L, id); lu x = ox + b->x + b->dx, y = oy + b->y + b->dy;
    if (b->type != BT_INLINE && b->type != BT_ABSPOS_ANCHOR && b->type != BT_TEXT) {
        lu r = x + b->bl + b->pl + b->w + b->pr + b->br + (b->mr > 0 ? b->mr : 0), bt = y + b->bt + b->pt + b->h + b->pb + b->bb;
        if (b->bl + b->pl + b->w + b->pr + b->br > 0 && b->bt + b->pt + b->h + b->pb + b->bb > 0) { if (r > *mx) *mx = r; if (bt > *my) *my = bt; }
    }
    int clip = cs_style(L->s, b->style)->overflow != OV_VISIBLE && !(b->flags & (BF_ROOT | BF_VPOV));
    lu cx = (b->type == BT_INLINE ? ox : x + b->bl + b->pl), cy = (b->type == BT_INLINE ? oy : y + b->bt + b->pt);
    if (clip) return;
    for (int g = 0; g < 1; g++) for (uint32_t k = b->first; k; k = lb_box(L, k)->next) { if (lb_box(L, k)->type == BT_ABSPOS_ANCHOR) continue; extent(L, k, cx, cy, mx, my); }
    for (uint32_t a = b->abs_first; a; a = lb_box(L, a)->abs_next) extent(L, a, x + b->bl, y + b->bt, mx, my);
    for (uint32_t i = 0; i < b->frag_n; i++) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i); if (f->kind == FR_TEXT || f->kind == FR_BOX) { lu r = cx + f->x + f->w, bt = cy + f->y + f->h; if (r > *mx) *mx = r; if (bt > *my) *my = bt; } }
}
int lb_layout(layout *L, lu vw, lu vh) { free(L->ext); L->ext = 0; L->next = 0; L->has_sticky = 0;
    lbox *r = lb_box(L, L->root); if (!r) return 0;
    L->vw = vw; L->vh = vh; L->frags.len = 0; strbuf_truncate(&L->text, L->text_base);
    for (uint32_t i = 1; i <= L->boxes.high; i++) { lbox *b = lb_box(L, i); b->flags &= (uint16_t)~(BF_INTR | BF_PLACED); b->frag_n = 0; b->base = LU_MIN; b->spec_h = -1; b->lw = -1; b->lsh = -2; }
    const cstyle *c = cs_style(L->s, r->style);
    r->spec_h = hlen(&c->height, vh);
    block_width(L, r, vw, 0, 0); lu hr = r->w; (void)hr;
    BF bf; bf_init(&bf, L); lu mbo = 0;
    lu ch = layout_children(&bf, L->root, 0, 0, 0, &mbo, 0);
    lu fb = bf_bottom(&bf); if (fb != LU_MIN && fb > ch) ch = fb; bf_free(&bf);
    apply_height(L, r, ch, vh);
    r->x = r->ml; r->y = r->mt; r->base = LU_MIN;
    if (L->d->quirks == 2 && r->h + r->pt + r->pb + r->bt + r->bb + r->mt + r->mb < vh) {
        r->h = vh - r->mt - r->mb - r->pt - r->pb - r->bt - r->bb; if (r->h < 0) r->h = 0;
        for (uint32_t k = r->first; k; k = lb_box(L, k)->next) { lbox *kb = lb_box(L, k); if (kb->node && dom_node_atom(L->d, kb->node) == T_body && kb->type == BT_BLOCK) {
                lu mbe = kb->mb;
                for (uint32_t q = kb->last; q; q = lb_box(L, q)->prev) { lbox *qb = lb_box(L, q); if ((qb->flags & (BF_FLOAT | BF_ABS)) || qb->type == BT_ABSPOS_ANCHOR || qb->type == BT_MARKER) continue; if (qb->type == BT_BLOCK && !kb->bb && !kb->pb) mbe = lb_collapse(mbe, lb_resolve_len(&cs_style(L->s, qb->style)->margin[2], kb->w, 0)); break; }
                lu nh = r->h - kb->y - mbe - kb->bt - kb->pt - kb->pb - kb->bb; if (nh > kb->h) kb->h = nh; } }
    }
    lb_do_abs(L, L->root);
    lu mx = vw, my = vh; extent(L, L->root, 0, 0, &mx, &my);
    L->doc_w = mx; L->doc_h = my;
    return !L->err;
}
