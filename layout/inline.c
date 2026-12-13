#include "lint.h"
#include "../core/unicode.h"
#include <stdlib.h>
#include <string.h>

enum { IT_WORD = 1, IT_SPACE, IT_NL, IT_OPEN, IT_CLOSE, IT_ATOMIC, IT_FLOAT, IT_ABS, IT_MARKER };
enum { IF_BRK = 1, IF_NOWRAP = 2, IF_PRE = 4, IF_DONE = 8, IF_SKIP = 16 };
typedef struct { uint8_t kind, flags; uint32_t box, off, len; lu w, wmin; } item;
typedef struct { layout *L; vec it; lu cw; int measure; int prev_space; int brk_next; int depth; } FL;

static uint32_t dec(const uint8_t *s, uint32_t n, uint32_t *i) {
    uint32_t c = s[*i]; (*i)++;
    if (c < 0x80) return c;
    int k = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (!k) return 0xfffd;
    c &= (uint32_t)(0x3f >> k);
    for (int j = 0; j < k && *i < n; j++) { if ((s[*i] & 0xc0) != 0x80) return 0xfffd; c = (c << 6) | (s[*i] & 0x3f); (*i)++; }
    return c;
}
static int enc(uint32_t c, char *o) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xc0 | (c >> 6)); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xe0 | (c >> 12)); o[1] = (char)(0x80 | ((c >> 6) & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xf0 | (c >> 18)); o[1] = (char)(0x80 | ((c >> 12) & 63)); o[2] = (char)(0x80 | ((c >> 6) & 63)); o[3] = (char)(0x80 | (c & 63)); return 4;
}
lu lb_text_width(const cstyle *c, const char *s, uint32_t n) {
    int font = (int)lb_font_for(c); int64_t acc = 0; lu extra = 0; uint32_t i = 0;
    while (i < n) {
        uint32_t cp = dec((const uint8_t *)s, n, &i);
        if (cp == '\t') acc += 8 * font_advance(font, ' '); else acc += font_advance(font, cp);
        extra += c->letter_spacing; if (cp == ' ') extra += c->word_spacing;
    }
    return (lu)(acc * c->font_size / 2048) + extra;
}

static item *push(FL *f, int kind, uint32_t box, lu w) { item *it = vec_push(&f->it, sizeof(item)); if (!it) { f->L->err = 1; return 0; } it->kind = (uint8_t)kind; it->box = box; it->w = w; return it; }
static int is_alnum(int c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80; }

static void emit_word(FL *f, uint32_t id, const cstyle *c, uint32_t off, uint32_t len, uint8_t flags) {
    layout *L = f->L; uint8_t brk = (uint8_t)(flags | (f->brk_next ? IF_BRK : 0)); f->brk_next = 0;
    lu w = lb_text_width(c, (const char *)L->text.data + off, len);
    int each = c->word_break == 1 && !(flags & IF_NOWRAP), fit = 0;
    if (!each && !(flags & IF_NOWRAP) && (c->word_break == 3 || c->overflow_wrap)) {
        if (f->measure) each = c->word_break == 3 || c->overflow_wrap == 2;
        else fit = f->cw > 0 && w > f->cw;
    }
    if (!each && !fit) { item *it = push(f, IT_WORD, id, w); if (!it) return; it->off = off; it->len = len; it->flags = brk; it->wmin = w; return; }
    for (uint32_t at = 0; at < len;) {
        uint32_t end = at; lu pw = 0;
        while (end < len) {
            uint32_t next = end + 1; while (next < len && (L->text.data[off + next] & 0xc0) == 0x80) next++;
            lu nw = lb_text_width(c, (const char *)L->text.data + off + at, next - at);
            if (end > at && (each || nw > f->cw)) break;
            end = next; pw = nw;
        }
        item *it = push(f, IT_WORD, id, pw); if (!it) return; it->off = off + at; it->len = end - at; it->flags = at ? (uint8_t)(flags | IF_BRK) : brk; it->wmin = pw;
        at = end;
    }
}
static void flatten_text(FL *f, uint32_t id) {
    layout *L = f->L; lbox *tb = lb_box(L, id); const cstyle *c = cs_style(L->s, tb->style);
    int ws = c->white_space; int collapse = ws == WS_NORMAL || ws == WS_NOWRAP || ws == WS_PRE_LINE; int nl_forced = ws == WS_PRE || ws == WS_PRE_WRAP || ws == WS_PRE_LINE;
    uint8_t base_flags = (uint8_t)((ws == WS_NOWRAP || ws == WS_PRE) ? IF_NOWRAP : 0);
    uint32_t so = tb->text_off, sn = tb->text_len; uint32_t wstart = L->text.len, wlen = 0; int capnext = 1;
    for (uint32_t i = 0; i < sn;) {
        const uint8_t *p = L->text.data + so; uint32_t st = i; uint32_t cp = dec(p, sn, &i); (void)st;
        int isws = cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f';
        if (!isws) {
            if (c->text_transform == TT_UPPERCASE) cp = uni_to_upper(cp); else if (c->text_transform == TT_LOWERCASE) cp = uni_to_lower(cp);
            else if (c->text_transform == TT_CAPITALIZE && capnext) cp = uni_to_upper(cp);
            capnext = 0; f->prev_space = 0;
            char b[4]; int k = enc(cp, b); strbuf_append(&L->text, b, (uint32_t)k); wlen += (uint32_t)k;
            if (cp == '-' && !(base_flags & IF_NOWRAP) && i < sn && is_alnum(L->text.data[so + i]) && wlen > 1) {
                emit_word(f, id, c, wstart, wlen, base_flags); f->brk_next = 1; wstart = L->text.len; wlen = 0;
            }
            continue;
        }
        capnext = 1;
        if (wlen) { emit_word(f, id, c, wstart, wlen, base_flags); wstart = L->text.len; wlen = 0; }
        if (cp == '\n' && nl_forced) { item *it = push(f, IT_NL, id, 0); if (!it) return; it->flags = base_flags; f->prev_space = 1; continue; }
        if (collapse) {
            if (f->prev_space) continue;
            f->prev_space = 1;
        } else if (cp == '\r' || cp == '\f') continue;
        else if (cp == '\n') cp = ' ';
        char sp = cp == '\t' ? '\t' : ' '; uint32_t off = L->text.len; strbuf_append(&L->text, &sp, 1);
        lu w = lb_text_width(c, &sp, 1);
        item *it = push(f, IT_SPACE, id, w); if (!it) return; it->off = off; it->len = 1; it->flags = (uint8_t)(base_flags | (collapse ? 0 : IF_PRE)); it->wmin = 0;
        wstart = L->text.len;
    }
    if (wlen) emit_word(f, id, c, wstart, wlen, base_flags);
}

static void marker_dims(layout *L, lbox *m, lu *w) {
    const cstyle *c = cs_style(L->s, m->style);
    if (m->text_len) *w = lb_text_width(c, lb_text(L, m), m->text_len); else *w = (lu)((int64_t)c->font_size * 7 / 8);
}
static void flatten(FL *f, uint32_t pid) {
    layout *L = f->L;
    if (++f->depth > 250) { f->depth--; return; }
    for (uint32_t k = lb_box(L, pid)->first; k; k = lb_box(L, k)->next) {
        lbox *b = lb_box(L, k);
        switch (b->type) {
        case BT_TEXT: flatten_text(f, k); break;
        case BT_BR: { item *it = push(f, IT_NL, k, 0); if (it) it->flags = 0; f->prev_space = 1; break; }
        case BT_ABSPOS_ANCHOR: push(f, IT_ABS, k, 0); break;
        case BT_MARKER: if (b->flags & BF_MARKER_INSIDE) { lu w; marker_dims(L, b, &w); item *it = push(f, IT_MARKER, k, w); if (it) it->wmin = w; f->prev_space = 0; } break;
        case BT_INLINE: {
            if (b->flags & BF_FLOAT) { push(f, IT_FLOAT, k, 0); break; }
            lb_resolve_box(L, b, f->cw);
            item *it = push(f, IT_OPEN, k, b->ml + b->bl + b->pl); if (it) it->wmin = it->w;
            flatten(f, k);
            it = push(f, IT_CLOSE, k, b->mr + b->br + b->pr); if (it) it->wmin = it->w;
            break; }
        default:
            if (b->flags & BF_FLOAT) { push(f, IT_FLOAT, k, 0); break; }
            if (b->flags & BF_ABS) break;
            if (b->flags & BF_INLINE_LEVEL) {
                lu w, wm;
                if (f->measure) {
                    lbox *bb = b; const cstyle *c = cs_style(L->s, bb->style); lb_resolve_box(L, bb, 0);
                    lu extra = bb->ml + bb->mr + bb->bl + bb->br + bb->pl + bb->pr;
                    if (b->type == BT_REPLACED) { lu rw, rh; lb_replaced_size(L, k, -1, &rw, &rh); w = rw + extra; wm = c->width.t == LT_PCT || c->max_w.t == LT_PCT ? extra : w; }
                    else if (c->width.t == LT_PX) w = wm = c->width.v + extra;
                    else { lu mn, mx; lb_intrinsic(L, k, &mn, &mx); w = mx + extra; wm = mn + extra; }
                } else {
                    lb_layout_atomic(L, k, f->cw, 1); b = lb_box(L, k);
                    w = b->ml + b->bl + b->pl + b->w + b->pr + b->br + b->mr; wm = w;
                }
                item *it = push(f, IT_ATOMIC, k, w); if (it) it->wmin = wm;
                f->prev_space = 0; f->brk_next = 0;
            }
            break;
        }
    }
    f->depth--;
}

void lb_inline_measure(layout *L, uint32_t id, lu *mnp, lu *mxp) {
    FL f; memset(&f, 0, sizeof f); f.L = L; f.measure = 1; f.cw = 0; f.prev_space = 1; vec_init(&f.it, MEM_LAYOUT);
    lbox *b = lb_box(L, id); (void)b;
    uint32_t tl = L->text.len;
    flatten(&f, id);
    lu mn = 0, mx = 0, line = 0, cur = 0; int lastspace = 0;
    for (uint32_t i = 0; i < f.it.len; i++) {
        item *it = vec_at(&f.it, sizeof(item), i);
        switch (it->kind) {
        case IT_WORD: if (it->flags & IF_BRK) { if (cur > mn) mn = cur; cur = 0; } cur += it->wmin; line += it->w; lastspace = 0; break;
        case IT_SPACE: if (!(it->flags & (IF_NOWRAP))) { if (cur > mn) mn = cur; cur = 0; } else cur += it->w; if (!lastspace || (it->flags & IF_PRE)) line += it->w; lastspace = 1; break;
        case IT_NL: if (cur > mn) mn = cur; cur = 0; if (line > mx) mx = line; line = 0; lastspace = 1; break;
        case IT_OPEN: case IT_CLOSE: cur += it->wmin; line += it->w; break;
        case IT_ATOMIC: case IT_MARKER: if (cur > mn) mn = cur; cur = 0; cur += it->wmin; line += it->w; lastspace = 0; if (cur > mn) mn = cur; cur = 0; break;
        default: break;
        }
    }
    if (cur > mn) mn = cur; if (line > mx) mx = line;
    for (uint32_t i = f.it.len; i-- > 0;) { item *it = vec_at(&f.it, sizeof(item), i); if (it->kind == IT_SPACE && !(it->flags & IF_PRE)) { mx -= it->w; if (mx < 0) mx = 0; } break; }
    strbuf_truncate(&L->text, tl); vec_free(&f.it, sizeof(item));
    *mnp = mn; *mxp = mx > mn ? mx : mn;
}

static int breakable_space(const item *it) { return it->kind == IT_SPACE && !(it->flags & IF_NOWRAP); }
static void fit_line(vec *items, uint32_t i0, lu avail, uint32_t *e, uint32_t *nx) {
    uint32_t n = items->len; lu cur = 0, cur_ns = 0; int seen = 0; int have_c = 0; uint32_t ce = 0, cn = 0; int prev_atom = 0;
    for (uint32_t i = i0; i < n; i++) {
        item *it = vec_at(items, sizeof(item), i);
        if (it->kind == IT_NL) { *e = i; *nx = i + 1; return; }
        if (it->kind == IT_SPACE) {
            if (!seen && !(it->flags & IF_PRE)) { it->flags |= IF_SKIP; continue; }
            it->flags &= (uint8_t)~IF_SKIP;
            if (breakable_space(it)) {
                if (!have_c || cn <= i) { have_c = 1; ce = i - 1; cn = i + 1; while (cn < n) { item *q = vec_at(items, sizeof(item), cn); if (q->kind == IT_SPACE && !(q->flags & IF_PRE)) cn++; else break; } }
                if (it->flags & IF_PRE) { cur_ns = cur + it->w; }
            } else cur_ns = cur + it->w;
            cur += it->w; if (it->flags & IF_PRE) cur_ns = cur;
            continue;
        }
        if (it->kind == IT_FLOAT || it->kind == IT_ABS) continue;
        int zero = (it->kind == IT_OPEN || it->kind == IT_CLOSE);
        int opp = ((it->flags & IF_BRK) || (it->kind == IT_ATOMIC && seen) || (prev_atom && !zero)) && seen;
        if (opp && !(it->flags & IF_NOWRAP && it->kind == IT_WORD && !(it->flags & IF_BRK))) { have_c = 1; ce = i - 1; cn = i; }
        lu nc = cur + it->w;
        if (nc > avail && have_c && seen && !zero && cn > i0 && ce >= i0 && ce < n && cn <= i) { *e = ce; *nx = cn; return; }
        cur = nc; cur_ns = nc; if (!zero) seen = 1;
        prev_atom = it->kind == IT_ATOMIC || it->kind == IT_MARKER;
        (void)cur_ns;
    }
    *e = n - 1; *nx = n;
}

typedef struct { uint32_t box; lu shift, asc, desc, rdx, rdy; uint32_t frag; uint8_t first; } sent;
#define MAXSTACK 64
typedef struct { sent s[MAXSTACK]; int n; } stk;

static void strut_of(const cstyle *c, lu *asc, lu *desc) {
    lu a = lb_font_asc(c), d = lb_font_desc(c), lh = lb_line_height(c); lu half = (lh - (a + d)) / 2;
    half = (half >= 0) ? (half / 64) * 64 : -((-half + 63) / 64) * 64;
    *asc = a + half; *desc = lh - *asc;
}
static lu va_shift(layout *L, const cstyle *c, const cstyle *pc, lu asc_c, lu desc_c, lu obj_h, int is_obj, lu pasc, lu pdesc) {
    switch (c->valign) {
    case VA_BASELINE: return 0;
    case VA_SUB: return -(pc->font_size / 5 + 64);
    case VA_SUPER: return pc->font_size / 3 + 64;
    case VA_LENGTH: { const clen *l = &c->valign_len; if (l->t == LT_PCT) return (lu)((int64_t)lb_line_height(c) * l->v / 6400); return l->v; }
    case VA_MIDDLE: { lu xh = (lu)((int64_t)font_xheight((int)lb_font_for(pc)) * pc->font_size / 2048); return xh / 2 - (is_obj ? obj_h / 2 : (asc_c - desc_c) / 2); }
    case VA_BMIDDLE: return is_obj ? -(obj_h / 2) : 0;
    case VA_TEXT_TOP: return pasc - (is_obj ? obj_h : asc_c);
    case VA_TEXT_BOTTOM: return (is_obj ? 0 : desc_c) - pdesc;
    default: return 0;
    }
    (void)L;
}

typedef struct { lu above, below; int mode; lu h; } contrib_t;

static const cstyle *stack_style(layout *L, lbox *blk, stk *st) { return cs_style(L->s, st->n ? lb_box(L, st->s[st->n - 1].box)->style : blk->style); }

static void atom_metrics(layout *L, lbox *b, lu *above, lu *below, lu *hm) {
    lu H = b->mt + b->bt + b->pt + b->h + b->pb + b->bb + b->mb; *hm = H;
    const cstyle *c = cs_style(L->s, b->style);
    if ((b->type == BT_ATOMIC || b->type == BT_REPLACED) && b->base != LU_MIN && c->overflow == OV_VISIBLE) { *above = b->mt + b->base; *below = H - *above; }
    else { *above = H; *below = 0; }
}

typedef struct {
    layout *L; lbox *blk; vec *items; vec *lf;
    lu line_top, base_y, x0, extra_sp; int nspaces;
    lu above, below, ta, ba;
    uint32_t last_text_frag; int has_last;
} LN;

static void walk_line(LN *ln, uint32_t a, uint32_t e, stk *st, int pass, lu *out_w) {
    layout *L = ln->L; lbox *blk = ln->blk; lu x = ln->x0; lu above = 0, below = 0, ta = 0, ba = 0;
    const cstyle *bc = cs_style(L->s, blk->style); lu sa, sd; strut_of(bc, &sa, &sd);
    int quirk = L->d->quirks != 0, strut = !quirk;
    if (quirk) { int atomic = 0, br = 0; for (uint32_t i = a; i <= e && i < ln->items->len; i++) { item *it = vec_at(ln->items, sizeof(item), i); if (it->kind == IT_ATOMIC) atomic = 1; else if (it->kind == IT_NL) br = 1; else if (it->kind == IT_MARKER) strut = 1; } if (br && !atomic) strut = 1; }
    above = strut ? sa : 0; below = strut ? sd : 0;
    ln->has_last = 0;
    if (pass == 1) {
        for (int i = 0; i < st->n; i++) {
            sent *s = &st->s[i]; lbox *b = lb_box(L, s->box); const cstyle *c = cs_style(L->s, b->style);
            lfrag *f = vec_push(ln->lf, sizeof(lfrag)); if (!f) { L->err = 1; return; }
            memset(f, 0, sizeof *f); f->box = s->box; f->kind = FR_BOX; f->x = x; f->flags = 0;
            lu by = ln->base_y - s->shift + s->rdy; f->x += s->rdx; f->base = by; f->y = by - lb_font_asc(c) - b->pt - b->bt; f->h = lb_font_asc(c) + lb_font_desc(c) + b->pt + b->pb + b->bt + b->bb;
            s->frag = ln->lf->len - 1; s->first = 0;
        }
    } else {
        for (int i = 0; i < st->n; i++) { sent *s = &st->s[i]; lu aa = s->asc - s->shift; lu dd = s->desc + s->shift; if (aa > above) above = aa; if (dd > below) below = dd; }
    }
    for (uint32_t i = a; i <= e && i < ln->items->len; i++) {
        item *it = vec_at(ln->items, sizeof(item), i); lu w = it->w;
        if ((it->flags & IF_SKIP) || (i > a && 0)) w = 0;
        lbox *b = lb_box(L, it->box);
        switch (it->kind) {
        case IT_OPEN: {
            const cstyle *c = cs_style(L->s, b->style); const cstyle *pc = stack_style(L, blk, st);
            lu pasc, pdesc; strut_of(pc, &pasc, &pdesc);
            lu asc, desc; strut_of(c, &asc, &desc);
            lu ca = lb_font_asc(c), cd = lb_font_desc(c);
            lu shift = (st->n ? st->s[st->n - 1].shift : 0) + va_shift(L, c, pc, asc, desc, 0, 0, lb_font_asc(pc), lb_font_desc(pc));
            if (st->n < MAXSTACK) {
                sent *s = &st->s[st->n++]; s->box = it->box; s->shift = shift; s->asc = asc; s->desc = desc; s->first = 1; s->frag = 0;
                lb_rel_offset(L, b, blk->w, -1); s->rdx = (st->n > 1 ? st->s[st->n - 2].rdx : 0) + b->dx; s->rdy = (st->n > 1 ? st->s[st->n - 2].rdy : 0) + b->dy;
                if (pass == 0) { lu aa = asc + shift, dd = desc - shift; if (!quirk || it->w) { if (aa > above) above = aa; if (dd > below) below = dd; } }
                else {
                    x += b->ml; lfrag *f = vec_push(ln->lf, sizeof(lfrag)); if (!f) { L->err = 1; return; }
                    memset(f, 0, sizeof *f); f->box = it->box; f->kind = FR_BOX; f->x = x + s->rdx; f->flags = 1;
                    lu by = ln->base_y - shift + s->rdy; f->base = by; f->y = by - ca - b->pt - b->bt; f->h = ca + cd + b->pt + b->pb + b->bt + b->bb; s->frag = ln->lf->len - 1;
                    x += b->bl + b->pl; continue;
                }
            }
            x += w; break; }
        case IT_CLOSE:
            if (st->n && st->s[st->n - 1].box == it->box) {
                sent *s = &st->s[st->n - 1];
                if (pass == 1) {
                    x += b->pr + b->br; lfrag *f = vec_at(ln->lf, sizeof(lfrag), s->frag); f->w = x + s->rdx - f->x; f->flags |= 2; x += b->mr;
                    st->n--; ln->has_last = 0; break;
                }
                st->n--;
            }
            x += w; break;
        case IT_WORD: case IT_SPACE: {
            const cstyle *c = cs_style(L->s, b->style);
            lu shift = st->n ? st->s[st->n - 1].shift : 0;
            if (pass == 0) { if (w || it->kind == IT_WORD) { lu aa, dd; strut_of(c, &aa, &dd); if (aa + shift > above) above = aa + shift; if (dd - shift > below) below = dd - shift; } x += w; break; }
            if (it->kind == IT_SPACE && (it->flags & IF_SKIP)) break;
            lu ww = w; if (it->kind == IT_SPACE && ln->nspaces && !(it->flags & IF_PRE)) ww += ln->extra_sp;
            lu rdx = st->n ? st->s[st->n - 1].rdx : 0, rdy = st->n ? st->s[st->n - 1].rdy : 0;
            lu by = ln->base_y - shift + rdy; lu asc = lb_font_asc(c), desc = lb_font_desc(c);
            if (ln->has_last) { lfrag *lf = vec_at(ln->lf, sizeof(lfrag), ln->last_text_frag); if (lf->box == it->box && lf->off + lf->len == it->off && lf->base == by && lf->x + lf->w == x + rdx && lf->kind == FR_TEXT) { lf->len += it->len; lf->w += ww; x += ww; if (ww != w) ln->has_last = 0; break; } }
            lfrag *f = vec_push(ln->lf, sizeof(lfrag)); if (!f) { L->err = 1; return; }
            memset(f, 0, sizeof *f); f->box = it->box; f->kind = FR_TEXT; f->x = x + rdx; f->w = ww; f->y = by - asc; f->h = asc + desc; f->base = by; f->off = it->off; f->len = it->len;
            ln->last_text_frag = ln->lf->len - 1; ln->has_last = ww == w; x += ww; break; }
        case IT_ATOMIC: case IT_MARKER: {
            const cstyle *c = cs_style(L->s, b->style); const cstyle *pc = stack_style(L, blk, st);
            lu pshift = st->n ? st->s[st->n - 1].shift : 0, ab, be, H;
            if (it->kind == IT_MARKER) { lu a2, d2; strut_of(c, &a2, &d2); ab = a2; be = d2; H = a2 + d2; }
            else atom_metrics(L, b, &ab, &be, &H);
            lu pasc = lb_font_asc(pc), pdesc = lb_font_desc(pc);
            int va = it->kind == IT_MARKER ? VA_BASELINE : c->valign;
            lu shift = pshift;
            if (va == VA_TOP || va == VA_BOTTOM) {
                if (pass == 0) { if (va == VA_TOP) { if (H > ta) ta = H; } else if (H > ba) ba = H; x += w; break; }
                lu ytop = va == VA_TOP ? ln->line_top : ln->line_top + (ln->above + ln->below) - H;
                if (it->kind == IT_ATOMIC) { b->x = x + b->ml + (st->n ? st->s[st->n - 1].rdx : 0); b->y = ytop + b->mt + (st->n ? st->s[st->n - 1].rdy : 0); lb_rel_offset(L, b, blk->w, -1); if (b->abs_first) lb_do_abs(L, it->box); }
                x += w; break;
            }
            if (va != VA_BASELINE) shift += va_shift(L, c, pc, ab, be, H, 1, pasc, pdesc);
            if (pass == 0) { if (ab + shift > above) above = ab + shift; if (be - shift > below) below = be - shift; x += w; break; }
            lu by = ln->base_y - shift; lu rdx = st->n ? st->s[st->n - 1].rdx : 0, rdy = st->n ? st->s[st->n - 1].rdy : 0;
            if (it->kind == IT_ATOMIC) { b->x = x + b->ml + rdx; b->y = by - ab + b->mt + rdy; lb_rel_offset(L, b, blk->w, -1); if (b->abs_first) lb_do_abs(L, it->box); }
            else {
                lfrag *f = vec_push(ln->lf, sizeof(lfrag)); if (!f) { L->err = 1; return; }
                memset(f, 0, sizeof *f); f->box = it->box; f->kind = FR_MARKER; f->x = x; f->w = w; f->y = by - ab; f->h = H; f->base = by;
            }
            ln->has_last = 0; x += w; break; }
        case IT_ABS: if (pass == 1) { b->x = x; b->y = ln->line_top; } break;
        default: break;
        }
    }
    if (pass == 1) {
        for (int i = 0; i < st->n; i++) { sent *s = &st->s[i]; lfrag *f = vec_at(ln->lf, sizeof(lfrag), s->frag); f->w = x + s->rdx - f->x; }
    }
    if (pass == 0) {
        if (ta + 0 > above + below) { below = ta - above; } if (ba > above + below) { above = ba - below; }
        ln->above = above; ln->below = below; ln->ta = ta; ln->ba = ba;
    }
    *out_w = x - ln->x0;
}

static lu last_base(layout *L, uint32_t id) {
    lbox *b = lb_box(L, id);
    if (b->frag_n) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + b->frag_n - 1); lu mx = f->base; for (uint32_t i = 0; i < b->frag_n; i++) { lfrag *g = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i); if (g->base > mx) mx = g->base; } return mx; }
    return LU_MIN;
}

typedef struct { uint32_t box, style; } fl_old;
typedef struct { uint32_t item, off; } fl_case;
static void fl_measure(layout *L, vec *items, uint32_t from) {
    for (uint32_t i = from; i < items->len; i++) {
        item *it = vec_at(items, sizeof(item), i); if (it->kind != IT_WORD && it->kind != IT_SPACE) continue;
        const cstyle *c = cs_style(L->s, lb_box(L, it->box)->style); it->w = lb_text_width(c, (const char *)L->text.data + it->off, it->len); if (it->kind == IT_WORD) it->wmin = it->w;
    }
}
static void fl_apply(layout *L, vec *items, uint32_t from, vec *old, vec *cased) {
    for (uint32_t i = from; i < items->len; i++) {
        item *it = vec_at(items, sizeof(item), i); if (it->kind != IT_WORD && it->kind != IT_SPACE) continue;
        lbox *tb = lb_box(L, it->box); if (!tb->first_line) continue;
        if (cs_style(L->s, tb->first_line)->text_transform == TT_UPPERCASE && it->kind == IT_WORD && it->len < 512) {
            char up[512]; for (uint32_t q = 0; q < it->len; q++) { char ch = (char)L->text.data[it->off + q]; up[q] = ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : ch; }
            fl_case *k = vec_push(cased, sizeof *k); if (!k) return; k->item = i; k->off = it->off; it->off = L->text.len; strbuf_append(&L->text, up, it->len); }
        if (tb->style == tb->first_line) continue;
        fl_old *o = vec_push(old, sizeof *o); if (!o) return; o->box = it->box; o->style = tb->style; tb->style = tb->first_line;
    }
    fl_measure(L, items, from);
}

static void inline_abs(layout *L, uint32_t blkid, uint32_t id, int depth) {
    for (uint32_t k = lb_box(L, id)->first; k && depth < 200; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); if (kb->type != BT_INLINE) continue;
        if (kb->abs_first) {
            lbox *blk = lb_box(L, blkid); lu x0 = 0, y0 = 0, x1 = 0, y1 = 0; int found = 0;
            for (uint32_t i = 0; i < blk->frag_n; i++) { const lfrag *f = vec_at(&L->frags, sizeof(lfrag), blk->frag_first + i); if (f->box != k || f->kind != FR_BOX) continue;
                if (!found) { x0 = f->x; y0 = f->y; found = 1; } if (f->x < x0) x0 = f->x; if (f->x + f->w > x1) x1 = f->x + f->w; y1 = f->y + f->h; }
            lu bl = kb->bl, bt = kb->bt, pl = kb->pl, pt = kb->pt, w = kb->w, h = kb->h;
            kb->w = x1 - x0 - bl - kb->br - pl - kb->pr; if (kb->w < 0) kb->w = 0;
            kb->h = y1 - y0 - bt - kb->bb - pt - kb->pb; if (kb->h < 0) kb->h = 0;
            lb_do_abs(L, k);
            for (uint32_t a = lb_box(L, k)->abs_first; a; a = lb_box(L, a)->abs_next) {
                lbox *ab = lb_box(L, a); const cstyle *c = cs_style(L->s, ab->style);
                if (c->off[3].t != LT_AUTO || c->off[1].t != LT_AUTO) ab->x += x0; else ab->x -= pl + bl;
                if (c->off[0].t != LT_AUTO || c->off[2].t != LT_AUTO) ab->y += y0; else ab->y -= pt + bt;
            }
            kb = lb_box(L, k); kb->w = w; kb->h = h;
        }
        inline_abs(L, blkid, k, depth + 1);
    }
}
static void inline_pct_heights(layout *L, uint32_t pid, lu cbh, int depth) {
    for (uint32_t k = lb_box(L, pid)->first; k && depth < 200; k = lb_box(L, k)->next) {
        lbox *b = lb_box(L, k); if (b->type == BT_INLINE) { inline_pct_heights(L, k, cbh, depth + 1); continue; }
        if (b->type != BT_REPLACED) continue; const cstyle *c = cs_style(L->s, b->style); if (c->height.t != LT_PCT) continue;
        b->spec_h = cbh >= 0 ? len_clamp64((int64_t)cbh * c->height.v / 6400 + c->height.add) : -1;
    }
}
void lb_inline_inner(BF *bf, uint32_t id, lu ox, lu oy, lu cw, lu *content_h) {
    layout *L = bf->L; lbox *blk = lb_box(L, id); const cstyle *bc = cs_style(L->s, blk->style);
    FL f; memset(&f, 0, sizeof f); f.L = L; f.cw = cw; f.prev_space = 1; vec_init(&f.it, MEM_LAYOUT);
    uint32_t tl = L->text.len; (void)tl;
    inline_pct_heights(L, id, lb_box(L, id)->spec_h, 0); flatten(&f, id);
    vec lf; vec_init(&lf, MEM_LAYOUT);
    lu y = 0, last_base_y = LU_MIN; uint32_t idx = 0; int first_line = 1; lu pending_clear = LU_MIN;
    stk st; st.n = 0; lu sa, sd; strut_of(bc, &sa, &sd); lu strut_h = sa + sd;
    lu indent = lb_resolve_len(&bc->text_indent, cw, 0);
    int guard = 0;
    while (idx < f.it.len && guard++ < 2000000) {
        if (pending_clear != LU_MIN) { if (pending_clear - oy > y) y = pending_clear - oy; pending_clear = LU_MIN; }
        uint32_t a = idx;
        for (;;) {
            item *it = vec_at(&f.it, sizeof(item), a); if (a >= f.it.len) break;
            if (it->kind == IT_FLOAT && !(it->flags & IF_DONE)) { it->flags |= IF_DONE; lb_place_float(bf, it->box, ox, oy, cw, y); a++; if (a >= f.it.len) break; continue; }
            break;
        }
        idx = a; if (idx >= f.it.len) break;
        uint32_t e, nx; lu l, r;
        vec old, cased; vec_init(&old, MEM_LAYOUT); vec_init(&cased, MEM_LAYOUT); uint32_t lf0 = lf.len; uint32_t bstyle = blk->style; int fl_on = first_line && blk->first_line;
        if (fl_on) { fl_apply(L, &f.it, idx, &old, &cased); blk->style = blk->first_line; bc = cs_style(L->s, blk->style); }
        for (int attempt = 0; attempt < 64; attempt++) {
            bf_edges(bf, oy + y, strut_h, ox, ox + cw, &l, &r);
            lu avail = r - l - (first_line ? indent : 0);
            fit_line(&f.it, idx, avail, &e, &nx);
            int placed = 0;
            for (uint32_t i = idx; i <= e && i < f.it.len; i++) { item *it = vec_at(&f.it, sizeof(item), i); if (it->kind == IT_FLOAT && !(it->flags & IF_DONE)) { it->flags |= IF_DONE; lb_place_float(bf, it->box, ox, oy, cw, y); placed = 1; } }
            if (placed) { bf_edges(bf, oy + y, strut_h, ox, ox + cw, &l, &r); avail = r - l - (first_line ? indent : 0); fit_line(&f.it, idx, avail, &e, &nx); }
            lu need = 0; for (uint32_t i = idx; i <= e && i < f.it.len; i++) { item *it = vec_at(&f.it, sizeof(item), i); if (!(it->flags & IF_SKIP) && (it->kind != IT_SPACE || i < e)) need += it->w; }
            if (need > avail && bf->floats.len) {
                lu nb = LU_MIN; for (uint32_t q = 0; q < bf->floats.len; q++) { const flt *fl = vec_at(&bf->floats, sizeof(flt), q); lu fb = fl->y + fl->h; if (fb > oy + y && fl->y < oy + y + strut_h && (nb == LU_MIN || fb < nb)) nb = fb; }
                if (nb != LU_MIN && nb > oy + y) { y = nb - oy; continue; }
            }
            break;
        }
        bf_edges(bf, oy + y, strut_h, ox, ox + cw, &l, &r);
        { uint32_t t = e; while (t >= idx && t < f.it.len) { item *it = vec_at(&f.it, sizeof(item), t); if (it->kind == IT_SPACE && !(it->flags & IF_PRE)) { it->flags |= IF_SKIP; if (t == 0) break; t--; } else if (it->kind == IT_CLOSE || it->kind == IT_OPEN || it->kind == IT_ABS || it->kind == IT_FLOAT) { if (t == 0) break; t--; } else break; } }
        int content = 0, has_nl = 0;
        for (uint32_t i = idx; i <= e && i < f.it.len; i++) { item *it = vec_at(&f.it, sizeof(item), i); if ((it->kind == IT_WORD) || it->kind == IT_ATOMIC || it->kind == IT_MARKER || (it->kind == IT_SPACE && !(it->flags & IF_SKIP)) || ((it->kind == IT_OPEN || it->kind == IT_CLOSE) && it->w)) content = 1; if (it->kind == IT_NL) has_nl = 1; }
        LN ln; memset(&ln, 0, sizeof ln); ln.L = L; ln.blk = blk; ln.items = &f.it; ln.lf = &lf; ln.line_top = y;
        stk st0 = st; lu lw0;
        ln.x0 = 0;
        if (content || has_nl) {
            walk_line(&ln, idx, e, &st0, 0, &lw0);
            lu lh = ln.above + ln.below; lu avail = r - l - (first_line ? indent : 0);
            lu left = l - ox + (first_line ? indent : 0);
            lu off = 0; int just = 0;
            if (lw0 < avail) {
                switch (bc->text_align) { case TA_RIGHT: off = avail - lw0; break; case TA_CENTER: case TA_WCENTER: off = (avail - lw0) / 2; break; case TA_JUSTIFY: just = 1; break; default: break; }
            }
            int nsp = 0; for (uint32_t i = idx; i <= e && i < f.it.len; i++) { item *it = vec_at(&f.it, sizeof(item), i); if (it->kind == IT_SPACE && !(it->flags & (IF_SKIP | IF_PRE))) nsp++; }
            ln.nspaces = 0; ln.extra_sp = 0;
            if (just && nx < f.it.len && !has_nl && nsp && bc->white_space != WS_PRE && bc->white_space != WS_NOWRAP) { ln.nspaces = nsp; ln.extra_sp = (avail - lw0) / nsp; }
            ln.x0 = left + off; ln.base_y = y + ln.above;
            stk st1 = st; lu lw1; walk_line(&ln, idx, e, &st1, 1, &lw1); st = st1;
            last_base_y = ln.base_y; y += lh;
            if (has_nl) { item *nl = vec_at(&f.it, sizeof(item), e); lbox *nb = lb_box(L, nl->box); if (nl->box && nb->type == BT_BR) { const cstyle *nc = cs_style(L->s, nb->style); if (nc->clear != CL_NONE) { lu cy = bf_clear_y(bf, nc->clear); if (cy != LU_MIN) pending_clear = cy; } } }
            first_line = 0;
        } else {
            lu wdummy; stk st1 = st; ln.x0 = l - ox; ln.base_y = y; walk_line(&ln, idx, e, &st1, 1, &wdummy);
            st = st1;
        }
        if (fl_on) {
            for (uint32_t i = lf0; i < lf.len; i++) { lfrag *fr = vec_at(&lf, sizeof(lfrag), i); if (fr->kind == FR_TEXT) fr->style = lb_box(L, fr->box)->style; }
            for (uint32_t k = 0; k < old.len; k++) { fl_old *o = vec_at(&old, sizeof(fl_old), k); lb_box(L, o->box)->style = o->style; }
            blk->style = bstyle; bc = cs_style(L->s, bstyle);
            for (uint32_t k = 0; k < cased.len; k++) { fl_case *c0 = vec_at(&cased, sizeof(fl_case), k); if (c0->item >= nx) ((item *)vec_at(&f.it, sizeof(item), c0->item))->off = c0->off; }
            fl_measure(L, &f.it, nx);
        }
        vec_free(&old, sizeof(fl_old)); vec_free(&cased, sizeof(fl_case));
        idx = nx;
    }
    if (pending_clear != LU_MIN && pending_clear - oy > y) y = pending_clear - oy;
    blk->frag_first = L->frags.len; blk->frag_n = 0;
    for (uint32_t i = 0; i < lf.len; i++) { lfrag *src = vec_at(&lf, sizeof(lfrag), i); lfrag *dst = vec_push(&L->frags, sizeof(lfrag)); if (!dst) { L->err = 1; break; } *dst = *src; blk->frag_n++; }
    vec_free(&lf, sizeof(lfrag)); vec_free(&f.it, sizeof(item));
    inline_abs(L, id, id, 0); blk = lb_box(L, id);
    if (last_base_y != LU_MIN) blk->base = blk->bt + blk->pt + last_base_y;
    *content_h = y;
    (void)last_base; (void)ox; (void)oy;
}
