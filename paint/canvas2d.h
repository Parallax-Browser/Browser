#ifndef CANVAS2D_H
#define CANVAS2D_H
#include <stdint.h>
#include <stddef.h>

typedef struct c2d c2d;
typedef struct c2d_paint c2d_paint;
typedef struct { float a, b, c, d, e, f; } c2d_mat;

enum { C2D_LINEAR = 1, C2D_RADIAL, C2D_CONIC, C2D_PATTERN };
enum { C2D_SRC_OVER, C2D_SRC_IN, C2D_SRC_OUT, C2D_SRC_ATOP, C2D_DST_OVER, C2D_DST_IN, C2D_DST_OUT, C2D_DST_ATOP, C2D_LIGHTER, C2D_COPY, C2D_XOR,
       C2D_MULTIPLY, C2D_SCREEN, C2D_OVERLAY, C2D_DARKEN, C2D_LIGHTEN, C2D_DIFFERENCE, C2D_EXCLUSION, C2D_HARD_LIGHT, C2D_COMP_N };

typedef struct {
    c2d_mat m;
    c2d_paint *fill_p, *stroke_p;
    uint32_t fill, stroke, shadow;
    float lw, miter, alpha, dashoff, blur, sdx, sdy, font_px;
    float dash[16];
    uint8_t ndash, cap, join, comp, smooth, font, italic, align, baseline;
    struct c2d_mask *clip;
} c2d_state;

c2d  *c2d_new(int w, int h);
void  c2d_free(c2d *c);
int   c2d_resize(c2d *c, int w, int h);
int   c2d_width(const c2d *c);
int   c2d_height(const c2d *c);
uint8_t *c2d_pixels(c2d *c);
c2d_state *c2d_st(c2d *c);
void  c2d_save(c2d *c);
void  c2d_restore(c2d *c);
void  c2d_reset(c2d *c);

c2d_paint *c2d_gradient(int type, const float *p);
c2d_paint *c2d_pattern(const uint8_t *rgba, int w, int h, int repeat_x, int repeat_y);
void  c2d_paint_stop(c2d_paint *p, float off, uint32_t argb);
void  c2d_paint_matrix(c2d_paint *p, c2d_mat m);
void  c2d_paint_ref(c2d_paint *p);
void  c2d_paint_unref(c2d_paint *p);
void  c2d_set_paint(c2d *c, int stroke, c2d_paint *p);

void c2d_begin(c2d *c);
void *c2d_path_take(c2d *c);
void  c2d_path_put(c2d *c, void *saved);
void c2d_move(c2d *c, float x, float y);
void c2d_line(c2d *c, float x, float y);
void c2d_quad(c2d *c, float cx, float cy, float x, float y);
void c2d_bezier(c2d *c, float x1, float y1, float x2, float y2, float x, float y);
void c2d_close(c2d *c);
void c2d_rect(c2d *c, float x, float y, float w, float h);
void c2d_round_rect(c2d *c, float x, float y, float w, float h, const float r[4]);
void c2d_ellipse(c2d *c, float x, float y, float rx, float ry, float rot, float a0, float a1, int ccw);
void c2d_arc_to(c2d *c, float x1, float y1, float x2, float y2, float r);

void c2d_fill(c2d *c, int evenodd);
void c2d_stroke(c2d *c);
void c2d_clip(c2d *c, int evenodd);
int  c2d_point_in_path(c2d *c, float x, float y, int evenodd);
int  c2d_point_in_stroke(c2d *c, float x, float y);
void c2d_fill_rect(c2d *c, float x, float y, float w, float h);
void c2d_stroke_rect(c2d *c, float x, float y, float w, float h);
void c2d_clear_rect(c2d *c, float x, float y, float w, float h);
void c2d_draw_image(c2d *c, const uint8_t *src, int sw, int sh, float sx, float sy, float cw, float ch, float dx, float dy, float dw, float dh);
void c2d_text(c2d *c, const uint16_t *s, uint32_t n, float x, float y, float maxw, int stroke);
float c2d_measure(const c2d_state *st, const uint16_t *s, uint32_t n);
void c2d_get_data(c2d *c, int x, int y, int w, int h, uint8_t *out);
void c2d_put_data(c2d *c, const uint8_t *src, int w, int h, int x, int y, int dx, int dy, int dw, int dh);
uint8_t *c2d_png(c2d *c, size_t *n);
#endif
