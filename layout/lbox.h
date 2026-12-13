#ifndef LBOX_H
#define LBOX_H
#include "../style/style.h"
#include "../paint/font.h"

enum { BT_BLOCK = 1, BT_INLINE, BT_TEXT, BT_ATOMIC, BT_REPLACED, BT_TABLE, BT_TCAPTION, BT_TROWGROUP, BT_TROW, BT_TCELL, BT_TCOLGROUP, BT_TCOL,
       BT_MARKER, BT_BR, BT_ABSPOS_ANCHOR };
enum { BF_FLOAT = 1, BF_ABS = 2, BF_ANON = 4, BF_INLINE_LEVEL = 8, BF_BFC = 16, BF_ROOT = 32, BF_MARKER_INSIDE = 64, BF_FIXED_VP = 128, BF_PLACED = 256, BF_BLOCK_IN_INLINE = 512, BF_QTOP = 2048, BF_QBOT = 4096, BF_VPOV = 8192 };
#define MEDIA_BAR 28
enum { RK_NONE, RK_IMG, RK_INPUT_TEXT, RK_INPUT_BUTTON, RK_INPUT_CHECK, RK_INPUT_RADIO, RK_INPUT_IMAGE, RK_SELECT, RK_TEXTAREA, RK_BUTTON, RK_IFRAME, RK_OBJECT, RK_HR, RK_FRAME, RK_CANVAS, RK_EMBED, RK_ISINDEX, RK_VIDEO, RK_AUDIO, RK_PROGRESS, RK_METER, RK_INPUT_RANGE, RK_INPUT_COLOR };
enum { FR_TEXT = 1, FR_BOX, FR_ATOMIC, FR_MARKER };

typedef struct {
    uint32_t parent, first, last, next, prev;
    uint32_t node, style;
    uint8_t type, rk, _p0, _p1;
    uint16_t flags, aux;
    lu x, y, w, h;
    lu ml, mr, mt, mb, pl, pr, pt, pb, bl, br, bt, bb;
    lu dx, dy;
    uint32_t frag_first, frag_n;
    uint32_t text_off, text_len;
    uint32_t aux1, aux2, abs_first, abs_next, owner;
    lu min_w, max_w, mt_out, mb_out, spec_h, base;
    uint32_t bc[4]; uint8_t bs[4];
    int32_t iw, ih;
    uint32_t ncols, nrows;
    uint32_t first_line;
    lu lw, lsh, lh;
} lbox;

typedef struct { uint32_t box; lu x, y, w, h, base; uint32_t off, len; uint8_t kind, flags, _p[2]; uint32_t style; } lfrag;

typedef struct {
    void *ctx;
    int (*image_size)(void *ctx, uint32_t node, const char *url, int *w, int *h);
    int (*media_size)(void *ctx, uint32_t node, int *w, int *h);
    int (*can_load)(void *ctx, const char *url);
    int canvas;
    const char *(*control_value)(void *ctx, uint32_t node);
} lenv;

typedef struct {
    pool boxes; vec frags; strbuf text;
    dom_document *d; cs_set *s; lenv env;
    uint32_t root; lu vw, vh, doc_w, doc_h;
    vec counters, anon_cache;
    uint32_t text_base;
    int err;
    int view_fixed;
    int has_sticky;
    struct lext { int32_t lo, hi; } *ext; uint32_t next;
} layout;

const char *lb_img_src(dom_document *d, uint32_t el, int vw, int vh, char *buf, size_t cap);
int lb_init(layout *L, dom_document *d, cs_set *s, const lenv *env);
void lb_free(layout *L);
int lb_build(layout *L);
int lb_layout(layout *L, lu viewport_w, lu viewport_h);
static inline lbox *lb_box(const layout *L, uint32_t id) { return id ? (lbox *)pool_get(&L->boxes, id) : 0; }
int lb_sticky(layout *L, lu scroll_x, lu scroll_y);
const char *lb_text(const layout *L, const lbox *b);
uint32_t lb_font_for(const cstyle *c);
lu lb_font_asc(const cstyle *c);
lu lb_font_desc(const cstyle *c);
lu lb_font_lh(const cstyle *c);
lu lb_line_height(const cstyle *c);
lu lb_text_width(const cstyle *c, const char *s, uint32_t n);
uint32_t lb_new_box(layout *L, int type, uint32_t node, uint32_t style);
void lb_append(layout *L, uint32_t parent, uint32_t child);
uint32_t cs_anon_style(cs_set *s, uint32_t parent_style, int display);
void lb_intrinsic(layout *L, uint32_t box, lu *minw, lu *maxw);
lu lb_resolve_len(const clen *l, lu base, lu autov);
void lb_layout_table(layout *L, uint32_t box, lu avail_w, lu *out_w, lu *out_h, int shrink);
void lb_table_intrinsic(layout *L, uint32_t box, lu *minw, lu *maxw);
void lb_layout_block_bfc(layout *L, uint32_t box, lu avail_w, lu forced_w, int shrink);
int lb_html_object(dom_document *d, uint32_t el, const char **url);
#endif
