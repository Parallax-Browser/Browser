#ifndef LINT_H
#define LINT_H
#include "lbox.h"
enum { BF_INTR = 1 << 10 };
typedef struct { lu x, y, w, h; uint8_t side; } flt;
typedef struct { layout *L; vec floats; lu min_top; } BF;

void bf_init(BF *bf, layout *L);
void bf_free(BF *bf);
void bf_edges(const BF *bf, lu y, lu h, lu cl, lu cr, lu *left, lu *right);
lu bf_clear_y(const BF *bf, int clear);
lu bf_bottom(const BF *bf);
void bf_place(BF *bf, lu cl, lu cr, lu y, lu mw, lu mh, int side, lu *ox, lu *oy);

void lb_resolve_box(layout *L, lbox *b, lu cbw);
void lb_block_inner(BF *bf, uint32_t id, lu ox, lu oy);
void lb_inline_inner(BF *bf, uint32_t id, lu ox, lu oy, lu cw, lu *content_h);
void lb_place_float(BF *bf, uint32_t fid, lu ox, lu oy, lu cbw, lu cur_y);
void lb_layout_atomic(layout *L, uint32_t id, lu cbw, int shrink);
void lb_replaced_size(layout *L, uint32_t id, lu cbw, lu *w, lu *h);
lu lb_collapse(lu a, lu b);
void lb_do_abs(layout *L, uint32_t cb);
void lb_inline_measure(layout *L, uint32_t id, lu *mn, lu *mx);
void lb_rel_offset(layout *L, lbox *b, lu cbw, lu cbh);
void lb_to_anc(layout *L, uint32_t box, uint32_t anc, lu *x, lu *y);
int lb_has_bfc(const lbox *b);
int lb_is_inflow_block(layout *L, lbox *c);
void lb_child_intr(layout *L, uint32_t id, lu *mn, lu *mx);
int lb_is_flex_or_grid(const cstyle *c);
lu lb_flex_grid(layout *L, uint32_t id);
void lb_flex_intrinsic(layout *L, uint32_t id, lu *minw, lu *maxw);
#define LU_MIN ((lu)-0x7fffffff)
#endif
