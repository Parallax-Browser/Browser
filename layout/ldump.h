#ifndef LDUMP_H
#define LDUMP_H
#include "lbox.h"
typedef void (*lb_rect_cb)(void *ctx, uint32_t index, uint32_t node, const char *tag, double x, double y, double w, double h);
typedef void (*lb_run_cb)(void *ctx, uint32_t frag, uint32_t box, double x, double y, double w, double h);
void lb_text_runs(layout *L, lb_run_cb cb, void *ctx);
void lb_element_rects(layout *L, lb_rect_cb cb, void *ctx);
#endif
