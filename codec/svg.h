#ifndef SVG_H
#define SVG_H
#include "../dom/dom.h"
#include "image.h"

typedef struct {
    void *ctx;
    void (*css)(void *ctx, uint32_t node, uint32_t *fill, uint32_t *stroke, uint8_t *set, int *hidden, uint32_t *color);
    uint32_t color;
} svg_env;

int svg_sniff(const uint8_t *b, uint32_t n);
int svg_intrinsic(dom_document *d, uint32_t svg, int *w, int *h);
int svg_render(dom_document *d, uint32_t svg, int w, int h, const svg_env *env, image *out);
int svg_file_size(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h);
int svg_file_render(const uint8_t *b, uint32_t n, int w, int h, image *out);
#endif
