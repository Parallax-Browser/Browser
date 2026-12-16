#include "mse.h"
#include "native_int.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MSE_BUFFERS 4
#define MSE_QUOTA (96u << 20)
#define MSE_CFGS 16
#define MSE_MAX_SAMPLES (1u << 21)

typedef struct { int id; uint32_t dur, size, flags; int kind; } trex;
typedef struct { size_t cap; uint32_t *dur; int64_t next_dts; } trackx;
typedef struct {
    uint8_t *data; size_t len, cap; uint64_t base;
    uint64_t parsed;
    native *n; struct mse_cfg cfg[MSE_CFGS]; int ncfg, vnew;
    trex tx[4]; int ntx; uint32_t vscale, ascale; int vid, aid;
    trackx v, a;
} sbuf;
struct mse { media base; int refs, nbuf, ended; sbuf *b[MSE_BUFFERS]; double duration, clock; };

static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t r64(const uint8_t *p) { return (uint64_t)r32(p) << 32 | r32(p + 4); }
#define TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

static int store_read(void *ctx, uint64_t off, uint8_t *buf, int cap) {
    sbuf *b = ctx; if (off < b->base || off - b->base > b->len || (size_t)cap > b->len - (size_t)(off - b->base)) return -1;
    memcpy(buf, b->data + (size_t)(off - b->base), (size_t)cap); return cap;
}
static const uint8_t *box(const uint8_t *p, const uint8_t *end, uint32_t *type, const uint8_t **body) {
    if (end - p < 8) return 0;
    uint64_t len = r32(p), head = 8; *type = r32(p + 4);
    if (len == 1) { if (end - p < 16) return 0; len = r64(p + 8); head = 16; }
    else if (!len) len = (uint64_t)(end - p);
    if (len < head || len > (uint64_t)(end - p)) return 0;
    *body = p + head; return p + len;
}

static void scan_moov(sbuf *b, const uint8_t *p, const uint8_t *end, int depth, int *id) {
    uint32_t t; const uint8_t *body, *next;
    for (; (next = box(p, end, &t, &body)); p = next) {
        if (depth < 6 && (t == TAG('m', 'o', 'o', 'v') || t == TAG('t', 'r', 'a', 'k') || t == TAG('m', 'd', 'i', 'a') || t == TAG('m', 'v', 'e', 'x'))) scan_moov(b, body, next, depth + 1, id);
        else if (t == TAG('t', 'k', 'h', 'd') && next - body >= 24) *id = (int)r32(body + (body[0] == 1 ? 20 : 12));
        else if (t == TAG('h', 'd', 'l', 'r') && next - body >= 12) { uint32_t h = r32(body + 8); if (h == TAG('v', 'i', 'd', 'e')) b->vid = *id; else if (h == TAG('s', 'o', 'u', 'n')) b->aid = *id; }
        else if (t == TAG('t', 'r', 'e', 'x') && next - body >= 24 && b->ntx < 4) { trex *x = &b->tx[b->ntx++]; x->id = (int)r32(body + 4); x->dur = r32(body + 12); x->size = r32(body + 16); x->flags = r32(body + 20); }
    }
}
static int new_cfg(sbuf *b, const mmp4_track *t) {
    if (!t->extra_size || t->extra_size > sizeof b->cfg[0].extra) return -1;
    for (int i = 0; i < b->ncfg; i++) if (b->cfg[i].extra_size == t->extra_size && b->cfg[i].nal_len == t->nal_len && !memcmp(b->cfg[i].extra, t->extra, t->extra_size)) return i;
    int i = b->ncfg < MSE_CFGS ? b->ncfg++ : MSE_CFGS - 1;
    memcpy(b->cfg[i].extra, t->extra, t->extra_size); b->cfg[i].extra_size = t->extra_size; b->cfg[i].nal_len = t->nal_len; b->cfg[i].width = t->width; b->cfg[i].height = t->height;
    return i;
}
static int init_segment(sbuf *b, const uint8_t *moov, size_t len) {
    int id = 0; b->ntx = 0; b->vid = b->aid = 0; scan_moov(b, moov, moov + len, 0, &id);
    mmp4 m; const char *err = 0; if (mmp4_open_index(&m, moov, len, UINT64_MAX >> 1, &err)) return 0;
    const mmp4_track *v = mmp4_find(&m, 1), *a = mmp4_find(&m, 2); native *n = b->n; int ok = v || a;
    if (v) {
        int c = v->width > 0 && v->height > 0 && v->width <= 4096 && (long)v->width * v->height <= 4096 * 2304 && v->nal_len >= 1 ? new_cfg(b, v) : -1;
        if (c < 0) ok = 0;
        else { b->vscale = v->timescale; int first = !n->vt; if (first) { n->vtrk = *v; n->vtrk.s = 0; n->vtrk.n = 0; n->vt = &n->vtrk; n->w = v->width; n->h = v->height; }
            b->vnew = c; b->v.next_dts = -1; if (first && !native_video_setup(n)) ok = 0; }
    }
    if (a) {
        int c = new_cfg(b, a);
        if (c < 0) ok = 0;
        else { b->ascale = a->timescale; b->a.next_dts = -1;
            if (!n->at) { n->atrk = *a; n->atrk.s = 0; n->atrk.n = 0; n->at = &n->atrk; n->acur = c; n->adec = maac_new(); if (!n->adec || maac_set_asc(n->adec, a->extra, a->extra_size)) ok = 0; else n->rate = (uint32_t)maac_get_info(n->adec)->sample_rate; }
            n->atrk.sample_rate = c; }
    }
    mmp4_close(&m); return ok;
}

typedef struct { mmp4_sample *s; uint32_t *dur; size_t n, cap; } frag;
static int frag_push(frag *f, const mmp4_sample *s, uint32_t dur) {
    if (f->n == f->cap) { size_t c = f->cap ? f->cap * 2 : 128; mmp4_sample *q = realloc(f->s, c * sizeof *q); if (!q) return 0; f->s = q; uint32_t *d = realloc(f->dur, c * sizeof *d); if (!d) return 0; f->dur = d; f->cap = c; }
    f->s[f->n] = *s; f->dur[f->n++] = dur; return 1;
}
static int merge(sbuf *b, int video, const frag *f) {
    native *n = b->n; mmp4_track *t = video ? &n->vtrk : &n->atrk; trackx *x = video ? &b->v : &b->a; uint8_t **cfg = video ? &n->vcfg : &n->acfg;
    int c = video ? b->vnew : t->sample_rate;
    if (!f->n) return 1;
    int64_t from = f->s[0].dts, to = f->s[f->n - 1].dts + f->dur[f->n - 1];
    size_t a = 0; while (a < t->n && t->s[a].dts < from) a++;
    size_t z = a; while (z < t->n && t->s[z].dts < to) z++;
    if (video && z > a) while (z < t->n && !t->s[z].sync) z++;
    size_t total = t->n - (z - a) + f->n; if (total > MSE_MAX_SAMPLES) return 0;
    if (total > x->cap) {
        size_t cap = total + total / 2 + 256;
        mmp4_sample *q = realloc(t->s, cap * sizeof *q); if (!q) return 0; t->s = q; uint32_t *d = realloc(x->dur, cap * sizeof *d); if (!d) return 0; x->dur = d; uint8_t *g = realloc(*cfg, cap); if (!g) return 0; *cfg = g;
        if (video) { double *p = realloc(n->pts, cap * sizeof *p); if (!p) return 0; n->pts = p; }
        x->cap = cap;
    }
    int in_the_past = a < t->n && a < (video ? n->vsample : n->asample);
    memmove(t->s + a + f->n, t->s + z, (t->n - z) * sizeof *t->s); memmove(x->dur + a + f->n, x->dur + z, (t->n - z) * sizeof *x->dur); memmove(*cfg + a + f->n, *cfg + z, t->n - z);
    memcpy(t->s + a, f->s, f->n * sizeof *t->s); memcpy(x->dur + a, f->dur, f->n * sizeof *x->dur); memset(*cfg + a, c, f->n);
    t->n = total;
    return in_the_past ? 2 : 1;
}
static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void reorder(native *n, int restart) {
    const mmp4_track *t = &n->vtrk;
    for (size_t i = 0; i < t->n; i++) n->pts[i] = (double)t->s[i].cts / t->timescale;
    qsort(n->pts, t->n, sizeof *n->pts, cmp_double);
    n->drained = 0;
    if (restart) { n->vsample = 0; n->vout = 0; n->have_shown = 0; n->shown = 0; native_video_setup(n); native_video_seek(n, n->last_t, 1); }
    else if (n->have_shown && n->shown >= t->n) n->have_shown = 0;
}
static int fragment(sbuf *b, const uint8_t *moof, const uint8_t *body, const uint8_t *end, uint64_t moof_off) {
    uint32_t t; const uint8_t *next, *p; uint64_t avail = b->base + b->len; frag fv = { 0, 0, 0, 0 }, fa = { 0, 0, 0, 0 }; int result = 1; int64_t vnext = b->v.next_dts, anext = b->a.next_dts;
    for (p = body; (next = box(p, end, &t, &body)); p = next) {
        if (t != TAG('t', 'r', 'a', 'f')) continue;
        const uint8_t *q, *qn, *qb; uint64_t base = moof_off, pos = 0; int have_pos = 0, video = 0, known = 0; uint32_t ddur = 0, dsize = 0, dflags = 0; int64_t dts = -1; frag *f = 0;
        for (q = body; (qn = box(q, next, &t, &qb)); q = qn) {
            size_t len = (size_t)(qn - qb);
            if (t == TAG('t', 'f', 'h', 'd') && len >= 8) {
                uint32_t fl = r32(qb) & 0xffffff; int id = (int)r32(qb + 4); const uint8_t *c = qb + 8, *ce = qn;
                video = id == b->vid && b->n->vt; known = video || (id == b->aid && b->n->at);
                for (int i = 0; i < b->ntx; i++) if (b->tx[i].id == id) { ddur = b->tx[i].dur; dsize = b->tx[i].size; dflags = b->tx[i].flags; }
                if ((fl & 1) && ce - c >= 8) { base = r64(c); c += 8; }
                if (fl & 2) c += 4;
                if ((fl & 8) && ce - c >= 4) { ddur = r32(c); c += 4; }
                if ((fl & 16) && ce - c >= 4) { dsize = r32(c); c += 4; }
                if ((fl & 32) && ce - c >= 4) { dflags = r32(c); c += 4; }
                f = video ? &fv : &fa;
            } else if (t == TAG('t', 'f', 'd', 't') && len >= 8) dts = qb[0] == 1 && len >= 12 ? (int64_t)r64(qb + 4) : (int64_t)r32(qb + 4);
            else if (t == TAG('t', 'r', 'u', 'n') && len >= 8 && known) {
                uint32_t fl = r32(qb) & 0xffffff, count = r32(qb + 4); const uint8_t *c = qb + 8; uint32_t first = dflags; int has_first = 0;
                if ((fl & 1) && qn - c >= 4) { pos = base + (uint64_t)(int64_t)(int32_t)r32(c); have_pos = 1; c += 4; }
                if ((fl & 4) && qn - c >= 4) { first = r32(c); has_first = 1; c += 4; }
                if (!have_pos) { pos = base; have_pos = 1; }
                size_t each = ((fl & 0x100) ? 4u : 0) + ((fl & 0x200) ? 4u : 0) + ((fl & 0x400) ? 4u : 0) + ((fl & 0x800) ? 4u : 0);
                if (count > 100000 || (each && count > (size_t)(qn - c) / each)) { result = -1; goto done; }
                if (dts < 0) dts = video ? vnext : anext; if (dts < 0) dts = 0;
                for (uint32_t i = 0; i < count; i++) {
                    uint32_t dur = ddur, size = dsize, flags = i == 0 && has_first ? first : dflags; int32_t cts = 0;
                    if (fl & 0x100) { dur = r32(c); c += 4; } if (fl & 0x200) { size = r32(c); c += 4; } if (fl & 0x400) { flags = r32(c); c += 4; } if (fl & 0x800) { cts = (int32_t)r32(c); c += 4; }
                    if (size > (4u << 20) || pos < b->base) { result = -1; goto done; }
                    if (pos + size > avail) { result = 0; goto done; }
                    mmp4_sample s = { pos, size, dts, dts + cts, !video || !(flags & 0x10000) };
                    if (!frag_push(f, &s, dur)) { result = -1; goto done; }
                    pos += size; dts += dur;
                }
                if (video) vnext = dts; else anext = dts;
            }
        }
    }
    (void)moof;
    b->v.next_dts = vnext; b->a.next_dts = anext;
    if (fv.n) { int r = merge(b, 1, &fv); if (!r) result = -1; else reorder(b->n, r == 2); }
    if (fa.n) { int r = merge(b, 0, &fa); if (!r) result = -1; else if (r == 2) b->n->asample = 0; }
done:
    free(fv.s); free(fv.dur); free(fa.s); free(fa.dur); return result;
}
static void update_duration(mse *s) {
    for (int k = 0; k < s->nbuf; k++) { sbuf *b = s->b[k]; const mmp4_track *t[2] = { &b->n->vtrk, &b->n->atrk }; const trackx *x[2] = { &b->v, &b->a };
        for (int i = 0; i < 2; i++) if (t[i]->n && t[i]->timescale) { double e = (double)(t[i]->s[t[i]->n - 1].dts + x[i]->dur[t[i]->n - 1]) / t[i]->timescale; if (e > s->duration) s->duration = e; }
        b->n->duration = s->duration; }
}
static void compact(sbuf *b) {
    uint64_t low = b->parsed; const mmp4_track *t[2] = { &b->n->vtrk, &b->n->atrk };
    for (int i = 0; i < 2; i++) for (size_t k = 0; k < t[i]->n; k++) if (t[i]->s[k].off < low) low = t[i]->s[k].off;
    if (low <= b->base + (1u << 20)) return;
    size_t drop = (size_t)(low - b->base); memmove(b->data, b->data + drop, b->len - drop); b->len -= drop; b->base = low;
}

static void s_close(media *m);
static const sbuf *video_buf(const mse *s) { for (int i = 0; i < s->nbuf; i++) if (s->b[i]->n->vt) return s->b[i]; return 0; }
static const sbuf *audio_buf(const mse *s) { for (int i = 0; i < s->nbuf; i++) if (s->b[i]->n->at) return s->b[i]; return 0; }
static void s_info(const media *m, int *w, int *h, double *duration, int *has_video, int *has_audio) {
    const mse *s = (const mse *)m; const sbuf *v = video_buf(s);
    *w = v ? v->n->w : 0; *h = v ? v->n->h : 0; *duration = s->duration; *has_video = v != 0; *has_audio = audio_buf(s) != 0;
}
static const uint8_t *s_frame(media *m, double t, int w, int h) { mse *s = (mse *)m; const sbuf *v = video_buf(s); if (!v) return 0; v->n->ended = s->ended; return media_frame(&v->n->base, t, w, h); }
static int s_audio(media *m, int16_t *out, int frames) { mse *s = (mse *)m; const sbuf *a = audio_buf(s); int got = a ? media_audio(&a->n->base, out, frames) : 0; s->clock += (double)got / MEDIA_RATE; return got; }
static void s_seek(media *m, double t) { mse *s = (mse *)m; const sbuf *a = audio_buf(s); s->clock = t < 0 ? 0 : t; if (a) media_audio_seek(&a->n->base, t); }
static double s_pos(const media *m) { return ((const mse *)m)->clock; }
static const media_ops mse_ops = { s_close, s_info, s_frame, s_audio, s_seek, s_pos };

mse *mse_new(void) { mse *s = calloc(1, sizeof *s); if (!s) return 0; s->base.ops = &mse_ops; s->refs = 1; return s; }
media *mse_media(mse *s) { s->refs++; return &s->base; }
void mse_release(mse *s) {
    if (!s || --s->refs) return;
    for (int i = 0; i < s->nbuf; i++) { sbuf *b = s->b[i]; if (b->n) { free(b->n->vtrk.s); free(b->n->atrk.s); free(b->n->vcfg); free(b->n->acfg); b->n->vt = b->n->at = 0; native_free(b->n); } free(b->v.dur); free(b->a.dur); free(b->data); free(b); }
    free(s);
}
static void s_close(media *m) { mse_release((mse *)m); }

static int within(const char *mime, const char *name, double limit) {
    const char *p = strstr(mime, name); return !p || strtod(p + strlen(name), 0) <= limit;
}
int mse_type_supported(const char *mime) {
    const char *eotf = strstr(mime, "eotf=");
    if (!within(mime, "width=", 1280) || !within(mime, "height=", 720) || !within(mime, "framerate=", 30) || (eotf && strncmp(eotf + 5, "bt709", 5))) return 0;
    return (!strncasecmp(mime, "video/mp4", 9) || !strncasecmp(mime, "audio/mp4", 9)) && native_can_play(mime); }
int mse_add_buffer(mse *s, const char *mime) {
    if (s->nbuf >= MSE_BUFFERS || !mse_type_supported(mime)) return -1;
    sbuf *b = calloc(1, sizeof *b); native *n = b ? calloc(1, sizeof *n) : 0; if (!n) { free(b); return -1; }
    b->n = n; n->kind = K_MP4; n->frag = 1; n->cfgs = b->cfg; n->src.ctx = b; n->src.read = store_read; n->src.size = -1; n->asrc = n->src;
    native_prepare(n);
    s->b[s->nbuf] = b; return s->nbuf++;
}
int mse_append(mse *s, int k, const uint8_t *d, size_t n) {
    if (k < 0 || k >= s->nbuf) return -1; sbuf *b = s->b[k];
    compact(b);
    if (n > MSE_QUOTA || b->len > MSE_QUOTA - n) return -2;
    if (b->len + n > b->cap) { size_t cap = b->cap ? b->cap * 2 : 1u << 20; while (cap < b->len + n) cap *= 2; uint8_t *q = realloc(b->data, cap); if (!q) return -2; b->data = q; b->cap = cap; }
    memcpy(b->data + b->len, d, n); b->len += n; s->ended = 0;
    for (;;) {
        const uint8_t *p = b->data + (size_t)(b->parsed - b->base), *end = b->data + b->len, *body; uint32_t t;
        const uint8_t *next = box(p, end, &t, &body);
        if (!next) { if (end - p >= 8 && r32(p) > 1 && r32(p) < 8) return -1; return 0; }
        if (t == TAG('m', 'o', 'o', 'v')) { if (!init_segment(b, p, (size_t)(next - p))) return -1; }
        else if (t == TAG('m', 'o', 'o', 'f')) {
            if (!b->n->vt && !b->n->at) return -1;
            int r = fragment(b, p, body, next, b->parsed); if (r < 0) return -1; if (!r) return 0;
            update_duration(s);
        }
        b->parsed += (uint64_t)(next - p);
    }
}
void mse_abort(mse *s, int k) {
    if (k < 0 || k >= s->nbuf) return; sbuf *b = s->b[k]; b->len = (size_t)(b->parsed - b->base); b->v.next_dts = b->a.next_dts = -1;
}
static void drop(sbuf *b, int video, double from, double to) {
    native *n = b->n; mmp4_track *t = video ? &n->vtrk : &n->atrk; uint32_t *dur = video ? b->v.dur : b->a.dur; uint8_t *cfg = video ? n->vcfg : n->acfg;
    if (!t->n || !t->timescale) return;
    size_t a = 0; while (a < t->n && (double)t->s[a].cts / t->timescale < from) a++;
    size_t z = a; while (z < t->n && (double)t->s[z].cts / t->timescale < to) z++;
    if (video) while (z < t->n && !t->s[z].sync) z++;
    if (z <= a) return;
    memmove(t->s + a, t->s + z, (t->n - z) * sizeof *t->s); memmove(dur + a, dur + z, (t->n - z) * sizeof *dur); memmove(cfg + a, cfg + z, t->n - z);
    size_t gone = z - a; t->n -= gone;
    size_t *next = video ? &n->vsample : &n->asample; size_t was = *next; if (*next >= z) *next -= gone; else if (*next > a) *next = a;
    if (!video) return;
    if (was >= z && n->vout >= z && (!n->have_shown || n->shown >= z)) { n->vout -= gone; if (n->have_shown) n->shown -= gone; reorder(n, 0); }
    else reorder(n, !(was <= a && n->vout <= a));
}
void mse_remove(mse *s, int k, double from, double to) { if (k < 0 || k >= s->nbuf || !(to > from)) return; drop(s->b[k], 1, from, to); drop(s->b[k], 0, from, to); compact(s->b[k]); }
void mse_end(mse *s, int ended) { s->ended = ended; for (int i = 0; i < s->nbuf; i++) s->b[i]->n->ended = ended; }
void mse_set_duration(mse *s, double d) { if (d >= 0) s->duration = d; for (int i = 0; i < s->nbuf; i++) s->b[i]->n->duration = s->duration; }
double mse_duration(const mse *s) { return s->duration; }

static int track_ranges(const mmp4_track *t, const uint32_t *dur, double *r, int max) {
    int n = 0; if (!t->n || !t->timescale) return 0;
    for (size_t i = 0; i < t->n; i++) {
        double a = (double)t->s[i].dts / t->timescale, z = a + (double)dur[i] / t->timescale;
        if (n && a <= r[2 * n - 1] + 0.15) { if (z > r[2 * n - 1]) r[2 * n - 1] = z; }
        else if (n < max) { r[2 * n] = a; r[2 * n + 1] = z; n++; }
    }
    return n;
}
static int intersect(double *a, int na, const double *b, int nb, int max) {
    double out[32]; int n = 0;
    for (int i = 0, j = 0; i < na && j < nb && n < max && n < 16;) {
        double lo = a[2 * i] > b[2 * j] ? a[2 * i] : b[2 * j], hi = a[2 * i + 1] < b[2 * j + 1] ? a[2 * i + 1] : b[2 * j + 1];
        if (hi > lo) { out[2 * n] = lo; out[2 * n + 1] = hi; n++; }
        if (a[2 * i + 1] < b[2 * j + 1]) i++; else j++;
    }
    memcpy(a, out, (size_t)n * 2 * sizeof *a); return n;
}
int mse_buffered(const mse *s, int k, double *r, int max) {
    if (max > 16) max = 16; int n = -1; double o[32];
    for (int i = 0; i < s->nbuf; i++) {
        if (k >= 0 && i != k) continue; const sbuf *b = s->b[i];
        if (!b->n->vt && !b->n->at) return 0;
        for (int v = 1; v >= 0; v--) {
            if (!(v ? (const void *)b->n->vt : (const void *)b->n->at)) continue;
            int m = track_ranges(v ? &b->n->vtrk : &b->n->atrk, v ? b->v.dur : b->a.dur, o, max);
            if (n < 0) { n = m; memcpy(r, o, (size_t)m * 2 * sizeof *r); } else n = intersect(r, n, o, m, max);
        }
    }
    return n < 0 ? 0 : n;
}
int mse_media_ended(const media *m) { return m && m->ops == &mse_ops && ((const mse *)m)->ended; }
double media_buffered_end(const media *m, double t) {
    if (!m) return t;
    if (m->ops != &mse_ops) return 1e18;
    double r[32]; int n = mse_buffered((const mse *)m, -1, r, 16);
    for (int i = 0; i < n; i++) if (t >= r[2 * i] - 0.15 && t < r[2 * i + 1]) return r[2 * i + 1];
    return t;
}
