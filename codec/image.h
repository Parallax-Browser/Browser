#ifndef IMAGE_H
#define IMAGE_H
#include <stdint.h>
#include <stddef.h>
typedef struct {
    uint32_t w, h, nframes;
    uint8_t *px;
    uint16_t *delay_cs;
    int loop;
    int has_alpha;
} image;
enum { IMG_PNG = 1, IMG_GIF, IMG_JPEG, IMG_BMP, IMG_SVG };
int img_sniff(const uint8_t *b, uint32_t n);
int img_decode(image *im, const uint8_t *b, uint32_t n);
int img_size(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h);
int img_decode_max(image *im, const uint8_t *b, uint32_t n, uint32_t max_px);
void img_free(image *im);
uint8_t *img_inflate(const uint8_t *s, size_t n, int zlib, size_t limit, size_t *outn);
#endif
