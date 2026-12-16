#include "media_backend.h"
#include <stdlib.h>
#include <stdio.h>
#include "../platform/platform.h"
#include <string.h>

typedef struct { const uint8_t *data; size_t n; } memsrc;
typedef struct { media base; media *inner; memsrc mem; } held;

static int mem_read(void *o, uint64_t off, uint8_t *buf, int cap) {
    const memsrc *m = o; if (off >= m->n) return 0; if ((uint64_t)cap > m->n - off) cap = (int)(m->n - off);
    memcpy(buf, m->data + off, (size_t)cap); return cap;
}
static void held_close(media *m) { held *h = (held *)m; media_close(h->inner); free(h); }
static void held_info(const media *m, int *w, int *h, double *d, int *v, int *a) { media_info(((const held *)m)->inner, w, h, d, v, a); }
static const uint8_t *held_frame(media *m, double t, int w, int h) { return media_frame(((held *)m)->inner, t, w, h); }
static int held_audio(media *m, int16_t *out, int n) { return media_audio(((held *)m)->inner, out, n); }
static void held_seek(media *m, double t) { media_audio_seek(((held *)m)->inner, t); }
static double held_pos(const media *m) { return media_audio_pos(((const held *)m)->inner); }
static const media_ops held_ops = { held_close, held_info, held_frame, held_audio, held_seek, held_pos };

media *media_open_source(const media_source *s) {
    if (!s || !s->size) return 0;
    media *m = native_open(s); return m ? m : ff_open(s);
}
media *media_open(const uint8_t *data, size_t n) {
    held *h = calloc(1, sizeof *h); if (!h || !n) { free(h); return 0; }
    h->base.ops = &held_ops; h->mem.data = data; h->mem.n = n;
    media_source src = { &h->mem, mem_read, (int64_t)n };
    h->inner = media_open_source(&src); if (!h->inner) { free(h); return 0; }
    return &h->base;
}
void media_close(media *m) { if (m) m->ops->close(m); }
void media_info(const media *m, int *w, int *h, double *duration, int *has_video, int *has_audio) { m->ops->info(m, w, h, duration, has_video, has_audio); }
const uint8_t *media_frame(media *m, double t, int w, int h) {
    static int on = -1; static uint64_t acc, calls, worst, last; if (on < 0) on = getenv("PARALLAX_TIMING") != 0;
    if (!on) return m->ops->frame(m, t, w, h);
    uint64_t a = plat_now_ms(); const uint8_t *r = m->ops->frame(m, t, w, h); uint64_t d = plat_now_ms() - a; acc += d; calls++; if (d > worst) worst = d;
    if (a - last >= 1000) { fprintf(stderr, "[time] media_frame %u calls %u ms total, worst %u ms (%dx%d)\n", (unsigned)calls, (unsigned)acc, (unsigned)worst, w, h); acc = calls = worst = 0; last = a; }
    return r;
}
int media_audio(media *m, int16_t *out, int frames) { return m->ops->audio(m, out, frames); }
void media_audio_seek(media *m, double t) { m->ops->audio_seek(m, t); }
double media_audio_pos(const media *m) { return m->ops->audio_pos(m); }
int media_can_play(const char *mime) { int a = native_can_play(mime), b = ff_can_play(mime); return a > b ? a : b; }
