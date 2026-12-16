#ifndef FONT_H
#define FONT_H
#include <stdint.h>
enum { FONT_SANS, FONT_SANS_BOLD, FONT_SERIF, FONT_SERIF_BOLD, FONT_MONO, FONT_MONO_BOLD, FONT_N };
typedef struct { int x0, y0, w, h; const uint8_t *a; } glyph_bmp;
int  font_advance(int font, uint32_t cp);
void font_vmetrics(int font, int *ascent, int *descent, int *linegap);
int  font_xheight(int font);
int  font_has(int font, uint32_t cp);
int  font_render(int font, uint32_t cp, float px, float subx, float skew, glyph_bmp *out);
void font_shutdown(void);
int  font_web_family(const char *name);
int  font_web_add(int family, int weight, const char *url, const uint8_t *data, uint32_t len);
int  font_web_have(int family, const char *url);
int  font_web_pick(int family, int weight);
void font_web_reset(void);
#endif
