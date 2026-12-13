#ifndef RENDER_H
#define RENDER_H
#include "../layout/lbox.h"
#include "../style/style.h"
typedef struct { uint32_t *px; int w, h; } canvas;
typedef struct {
    void *ctx;
    int (*draw_image)(void *ctx, uint32_t node, const char *url, canvas *cv, int dx, int dy, int dw, int dh, int clip[4]);
    int (*image_dims)(void *ctx, const char *url, int *w, int *h);
    int (*draw_image_region)(void *ctx, const char *url, canvas *cv, int dx, int dy, int clip[4]);
    const char *(*control_value)(void *ctx, uint32_t node);
    int (*control_checked)(void *ctx, uint32_t node);
    int (*text_selection)(void *ctx, uint32_t frag, uint32_t *from, uint32_t *to);
    const char *(*file_name)(void *ctx, uint32_t node);
    int (*list_top)(void *ctx, uint32_t node);
    int (*draw_media)(void *ctx, uint32_t node, canvas *cv, int x, int y, int w, int h, const int clip[4]);
    int (*media_state)(void *ctx, uint32_t node, double *t, double *duration, int *playing);
    int (*control_caret)(void *ctx, uint32_t node, uint32_t *caret, uint32_t *anchor);
} renv;
int  rd_canvas_init(canvas *cv, int w, int h);
void rd_canvas_free(canvas *cv);
const char *rd_wrap_line(const cstyle *c, const char *s, lu width, const char **end);
uint32_t rd_field_offset(const cstyle *c, const char *val, int multi, lu width, int height, int focused, uint32_t caret, int dx, int dy);
uint32_t rd_field_line_move(const cstyle *c, const char *val, lu width, uint32_t caret, int dir);
uint32_t rd_offset_at(const cstyle *c, const char *s, uint32_t n, int x);
void rd_render(layout *L, canvas *cv, int scroll_x, int scroll_y, const renv *env);
int  rd_write_png(const canvas *cv, const char *path);
#endif
