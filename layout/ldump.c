#include "ldump.h"
#include <stdlib.h>

static lu *BX, *BY;
static void place(layout *L, uint32_t id, lu cx, lu cy) {
    lbox *b = lb_box(L, id); BX[id] = cx + b->x + b->dx; BY[id] = cy + b->y + b->dy; if (b->flags & BF_ROOT) { BX[id] = b->x; BY[id] = b->y; }
    lu ox = BX[id] + b->bl + b->pl, oy = BY[id] + b->bt + b->pt;
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k);
        if (kb->type == BT_INLINE) {
            uint32_t q[256]; int sp = 0; BX[k] = ox; BY[k] = oy; q[sp++] = k;
            while (sp) { uint32_t i2 = q[--sp]; lbox *ib = lb_box(L, i2); for (uint32_t a = ib->abs_first; a; a = lb_box(L, a)->abs_next) place(L, a, ox + ib->bl, oy + ib->bt);
                for (uint32_t m = lb_box(L, i2)->first; m; m = lb_box(L, m)->next) { lbox *mb = lb_box(L, m); if (mb->type == BT_INLINE) { BX[m] = ox; BY[m] = oy; if (sp < 255) q[sp++] = m; } else if (mb->type != BT_TEXT && mb->type != BT_ABSPOS_ANCHOR) place(L, m, ox, oy); } }
        } else if (kb->type != BT_TEXT && kb->type != BT_ABSPOS_ANCHOR) place(L, k, ox, oy);
    }
    for (uint32_t a = b->abs_first; a; a = lb_box(L, a)->abs_next) place(L, a, BX[id] + b->bl, BY[id] + b->bt);
}
void lb_text_runs(layout *L, lb_run_cb cb, void *ctx) {
    uint32_t nb = L->boxes.high; BX = calloc(nb + 2, sizeof(lu)); BY = calloc(nb + 2, sizeof(lu));
    if (BX && BY) {
        place(L, L->root, 0, 0);
        for (uint32_t i = 1; i <= nb; i++) {
            lbox *b = lb_box(L, i); if (!b->frag_n) continue; lu cx = BX[i] + b->bl + b->pl, cy = BY[i] + b->bt + b->pt;
            for (uint32_t q = 0; q < b->frag_n; q++) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + q); if (f->kind != FR_TEXT || !f->len) continue;
                cb(ctx, b->frag_first + q, f->box, (double)(cx + f->x) / 64, (double)(cy + f->y) / 64, (double)f->w / 64, (double)f->h / 64); }
        }
    }
    free(BX); free(BY); BX = BY = 0;
}
void lb_element_rects(layout *L, lb_rect_cb cb, void *ctx) {
    dom_document *d = L->d; uint32_t nb = L->boxes.high;
    BX = calloc(nb + 2, sizeof(lu)); BY = calloc(nb + 2, sizeof(lu));
    lu *ux0 = malloc((nb + 2) * sizeof(lu)), *uy0 = malloc((nb + 2) * sizeof(lu)), *ux1 = malloc((nb + 2) * sizeof(lu)), *uy1 = malloc((nb + 2) * sizeof(lu));
    uint32_t *map = calloc(d->nodes.high + 2, sizeof(uint32_t));
    if (!BX || !BY || !ux0 || !uy0 || !ux1 || !uy1 || !map) goto out;
    place(L, L->root, 0, 0);
    for (uint32_t i = 0; i <= nb + 1; i++) { ux0[i] = uy0[i] = 0x7fffffff; ux1[i] = uy1[i] = -0x7fffffff; }
    for (uint32_t i = 1; i <= nb; i++) {
        lbox *b = lb_box(L, i); if (!b->frag_n) continue; lu cx = BX[i] + b->bl + b->pl, cy = BY[i] + b->bt + b->pt;
        for (uint32_t q = 0; q < b->frag_n; q++) {
            lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + q); if (f->kind != FR_BOX && f->kind != FR_TEXT) continue; uint32_t tgt = f->box;
            if (f->kind == FR_TEXT) { lbox *tb = lb_box(L, tgt); tgt = tb->parent; if (lb_box(L, tgt)->type != BT_INLINE || f->len == 0) continue; }
            if (cx + f->x < ux0[tgt]) ux0[tgt] = cx + f->x; if (cy + f->y < uy0[tgt]) uy0[tgt] = cy + f->y;
            if (cx + f->x + f->w > ux1[tgt]) ux1[tgt] = cx + f->x + f->w; if (cy + f->y + f->h > uy1[tgt]) uy1[tgt] = cy + f->y + f->h;
        }
    }
    for (uint32_t i = 1; i <= nb; i++) {
        lbox *b = lb_box(L, i); if (b->type == BT_INLINE || b->type == BT_TEXT || b->type == BT_ABSPOS_ANCHOR || b->type == BT_MARKER || (b->flags & (BF_INLINE_LEVEL | BF_FLOAT | BF_ABS)) || !b->parent) continue;
        for (uint32_t a = b->parent; a && lb_box(L, a)->type == BT_INLINE; a = lb_box(L, a)->parent) {
            lu w = b->bl + b->pl + b->w + b->pr + b->br, h = b->bt + b->pt + b->h + b->pb + b->bb;
            if (BX[i] < ux0[a]) ux0[a] = BX[i]; if (BY[i] < uy0[a]) uy0[a] = BY[i]; if (BX[i] + w > ux1[a]) ux1[a] = BX[i] + w; if (BY[i] + h > uy1[a]) uy1[a] = BY[i] + h;
        }
    }
    for (uint32_t i = 1; i <= nb; i++) { lbox *b = lb_box(L, i); if (b->node && b->type != BT_MARKER && b->type != BT_ABSPOS_ANCHOR && b->type != BT_TEXT && !map[b->node] && !((b->flags & BF_ANON) && b->type != BT_TCELL)) map[b->node] = i; }
    typedef struct { uint32_t node, parent; double x, y, w, h; uint8_t fill; } erec; erec *rec = 0; uint32_t nrec = 0, caprec = 0, pidx[512];
    dom_flat *walk = malloc(512 * sizeof *walk); if (!walk) goto out;
    int depth = 0; uint32_t it = dom_flat_first(d, dom_document_node(d), &walk[0]);
    while (it || depth) {
        if (!it) { dom_flat_end(&walk[depth]); it = dom_flat_next(d, &walk[--depth]); continue; }
        if (dom_node_kind(d, it) == DOM_ELEMENT) {
            uint32_t bid = map[it]; double x = 0, y = 0, w = 0, h = 0;
            if (bid) {
                lbox *b = lb_box(L, bid);
                if (b->type == BT_INLINE) { if (ux1[bid] > ux0[bid] || uy1[bid] > uy0[bid]) { x = ux0[bid] / 64.0; y = uy0[bid] / 64.0; w = (ux1[bid] - ux0[bid]) / 64.0; h = (uy1[bid] - uy0[bid]) / 64.0; } }
                else { x = BX[bid] / 64.0; y = BY[bid] / 64.0; w = (b->bl + b->pl + b->w + b->pr + b->br) / 64.0; h = (b->bt + b->pt + b->h + b->pb + b->bb) / 64.0; }
            }
            if (nrec == caprec) { uint32_t nc = caprec ? caprec * 2 : 256; erec *q = realloc(rec, (size_t)nc * sizeof *q); if (!q) break; rec = q; caprec = nc; }
            rec[nrec] = (erec){ it, depth ? pidx[depth - 1] : 0xffffffffu, x, y, w, h, (uint8_t)(w == 0 && h == 0 && (!bid || lb_box(L, bid)->type == BT_INLINE)) }; nrec++;
        }
        uint32_t ch = 0;
        if (dom_node_kind(d, it) == DOM_ELEMENT && depth < 500) ch = dom_flat_first(d, it, &walk[depth + 1]);
        if (ch) { pidx[depth] = nrec ? nrec - 1 : 0xffffffffu; depth++; it = ch; } else { if (dom_node_kind(d, it) == DOM_ELEMENT && depth < 500) dom_flat_end(&walk[depth + 1]); it = dom_flat_next(d, &walk[depth]); }
    }
    dom_flat_end(&walk[0]); free(walk);
    for (uint32_t i = nrec; i-- > 0;) {
        erec *r = &rec[i]; if (r->parent == 0xffffffffu || (r->w == 0 && r->h == 0)) continue; erec *q = &rec[r->parent]; if (!q->fill) continue;
        if (q->w == 0 && q->h == 0) { q->x = r->x; q->y = r->y; q->w = r->w; q->h = r->h; }
        else { double x1 = q->x + q->w > r->x + r->w ? q->x + q->w : r->x + r->w, y1 = q->y + q->h > r->y + r->h ? q->y + q->h : r->y + r->h; if (r->x < q->x) q->x = r->x; if (r->y < q->y) q->y = r->y; q->w = x1 - q->x; q->h = y1 - q->y; }
    }
    for (uint32_t i = 0; i < nrec; i++) cb(ctx, i, rec[i].node, dom_node_name(d, rec[i].node), rec[i].x, rec[i].y, rec[i].w, rec[i].h);
    free(rec);
out:
    free(map); free(ux0); free(uy0); free(ux1); free(uy1); free(BX); free(BY); BX = BY = 0;
}
