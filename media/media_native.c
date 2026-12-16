#include "media_backend.h"
#include "../third_party/miniav/include/m264.h"
#include "../third_party/miniav/include/maac.h"
#include "../third_party/miniav/include/mmp4.h"
#include <stdlib.h>
#include "../platform/platform.h"
#include <string.h>
#include <strings.h>

typedef struct pdmp3_handle_s pdmp3_handle_s;
void *pdmp3_new_stream(void);
int pdmp3_frame_opaque(void *h, const unsigned char *frame, unsigned len, short *pcm);

#define MAX_INDEX (24u << 20)
#define MAX_SAMPLE (4u << 20)
#define MAX_W 4096
#define MAX_PIXELS (4096 * 2304)

#include "native_int.h"
#if defined(__WIIU__) || defined(__ANDROID_PORT__)
#include "../third_party/miniav/wiiu/hwdec.h"
#define HW_OPEN(n, e, es) ((n)->hw_off ? 0 : (void *)whd_open(e, es, (n)->w, (n)->h))
#define HW_CLOSE(n) whd_close((whd *)(n)->hw)
#define HW_FEED(n, b, sz, nl, sy) whd_feed((whd *)(n)->hw, b, sz, nl, sy)
#define HW_NEXT(n, f) whd_next((whd *)(n)->hw, f)
#define HW_FLUSH(n) whd_flush((whd *)(n)->hw)
#else
#define HW_OPEN(n, e, es) ((void)(n), (void)(e), (void)(es), (void *)0)
#define HW_CLOSE(n) ((void)(n))
#define HW_FEED(n, b, sz, nl, sy) (-1)
#define HW_NEXT(n, f) 0
#define HW_FLUSH(n) ((void)(n))
#endif

static int src_read(native *n, uint64_t off, void *dst, size_t len) {
    uint8_t *d = dst;
    while (len) { int got = n->src.read(n->src.ctx, off, d, len > 65536 ? 65536 : (int)len); if (got <= 0 || (size_t)got > len) return 0; off += (unsigned)got; d += got; len -= (size_t)got; }
    return 1;
}
static int ext_read(const media_source *src, uint64_t off, void *dst, size_t len) { return src->read(src->ctx, off, dst, (int)len) == (int)len; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int grow(uint8_t **b, uint32_t *cap, uint32_t need) {
    if (need <= *cap) return 1;
    uint8_t *q = realloc(*b, need); if (!q) return 0; *b = q; *cap = need; return 1;
}

static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static int video_reset(native *n) {
    m264_free(n->vdec); n->vdec = 0; if (n->hw) HW_CLOSE(n); n->hw = 0;
    n->pending = n->drained = 0; n->nalpos = n->nallen = 0;
    const uint8_t *e = n->vt->extra; size_t es = n->vt->extra_size;
    if (n->frag) { n->vcur = n->vsample < n->vt->n ? n->vcfg[n->vsample] : 0; e = n->cfgs[n->vcur].extra; es = n->cfgs[n->vcur].extra_size; n->vtrk.nal_len = n->cfgs[n->vcur].nal_len; n->w = n->cfgs[n->vcur].width; n->h = n->cfgs[n->vcur].height; }
    if (es < 7) return 0;
    if ((n->hw = HW_OPEN(n, e, es)) != 0) return 1;
    n->vdec = m264_new();
    if (!n->vdec) return 0;
    const uint8_t *end = e + es, *p = e + 5;
    for (int set = 0; set < 2; set++) {
        if (p >= end) return 0; int count = *p++; if (!set) count &= 31;
        while (count--) {
            if (end - p < 2) return 0; size_t l = (size_t)p[0] << 8 | p[1]; p += 2; if (l > (size_t)(end - p)) return 0;
            m264_frame f; if (m264_decode_nal(n->vdec, p, l, &f) < 0) return 0; p += l;
        }
    }
    return 1;
}
static int mp4_open_native(native *n) {
    uint64_t off = 0, size = n->src.size < 0 ? UINT64_MAX >> 1 : (uint64_t)n->src.size; uint8_t h[16]; uint32_t mlen = 0; uint64_t moff = 0;
    for (int boxes = 0; boxes < 64 && off + 8 <= size && !mlen; boxes++) {
        if (!src_read(n, off, h, 8)) return 0;
        uint64_t len = be32(h), head = 8;
        if (len == 1) { if (!src_read(n, off + 8, h + 8, 8)) return 0; len = (uint64_t)be32(h + 8) << 32 | be32(h + 12); head = 16; }
        else if (!len) len = size - off;
        if (len < head || len > size - off) return 0;
        if (!memcmp(h + 4, "moof", 4)) return 0;
        if (!memcmp(h + 4, "moov", 4)) { if (len > MAX_INDEX) return 0; moff = off; mlen = (uint32_t)len; }
        off += len;
    }
    if (!mlen || !(n->moov = malloc(mlen)) || !src_read(n, moff, n->moov, mlen)) return 0;
    const char *err = 0; if (mmp4_open_index(&n->mp4, n->moov, mlen, size, &err)) return 0;
    n->vt = mmp4_find(&n->mp4, 1); n->at = mmp4_find(&n->mp4, 2);
    if (n->vt && !n->vt->n) n->vt = 0; if (n->at && !n->at->n) n->at = 0;
    if (!n->vt && !n->at) return 0;
    if (n->vt) {
        const mmp4_track *t = n->vt;
        if (t->width <= 0 || t->height <= 0 || t->width > MAX_W || (long)t->width * t->height > MAX_PIXELS || t->nal_len < 1) return 0;
        n->w = t->width; n->h = t->height;
        if (!video_reset(n)) return 0;
        n->pts = malloc(t->n * sizeof *n->pts); if (!n->pts) return 0;
        for (size_t i = 0; i < t->n; i++) n->pts[i] = (double)t->s[i].cts / t->timescale;
        qsort(n->pts, t->n, sizeof *n->pts, cmp_double);
        double first = n->pts[0]; for (size_t i = 0; i < t->n; i++) n->pts[i] -= first;
        n->duration = n->pts[t->n - 1] + (t->n > 1 ? n->pts[t->n - 1] / (double)(t->n - 1) : 0.04);
        const mmp4_sample *s = &t->s[0]; if (s->size > MAX_SAMPLE || !grow(&n->vbuf, &n->vcap, s->size) || !src_read(n, s->off, n->vbuf, s->size)) return 0;
        for (size_t p = 0; n->vdec && p + (size_t)t->nal_len <= s->size;) {
            size_t l = 0; for (int i = 0; i < t->nal_len; i++) l = l << 8 | n->vbuf[p + i]; p += (size_t)t->nal_len; if (l > s->size - p) break;
            m264_frame f; int r = m264_decode_nal(n->vdec, n->vbuf + p, l, &f); if (r == M264_UNSUPPORTED) return 0; p += l;
        }
        if (!video_reset(n)) return 0;
    }
    if (n->at) {
        n->adec = maac_new(); if (!n->adec || maac_set_asc(n->adec, n->at->extra, n->at->extra_size)) { maac_free(n->adec); n->adec = 0; n->at = 0; if (!n->vt) return 0; }
        else { n->rate = (uint32_t)maac_get_info(n->adec)->sample_rate; const mmp4_sample *last = &n->at->s[n->at->n - 1]; double d = (double)last->dts / n->at->timescale; if (d > n->duration) n->duration = d; }
    }
    return 1;
}
static size_t video_rank(const native *n, size_t sample) {
    const mmp4_track *tr = n->vt; double first = n->frag ? 0 : (double)tr->s[0].cts / tr->timescale;
    double at = (double)tr->s[sample].cts / tr->timescale - first; size_t rank = 0;
    while (rank < tr->n && n->pts[rank] < at - 1e-6) rank++;
    return rank;
}
static int video_next(native *n, m264_frame *f) {
    const mmp4_track *t = n->vt;
    for (;;) {
        if (n->hw) { if (HW_NEXT(n, f)) return 1; }
        else if (n->pending) { if (m264_next_frame(n->vdec, f) == M264_FRAME) return 1; n->pending = 0; }
        if (!n->hw && n->nalpos + (size_t)t->nal_len <= n->nallen) {
            size_t l = 0; for (int i = 0; i < t->nal_len; i++) l = l << 8 | n->vbuf[n->nalpos + i]; n->nalpos += (size_t)t->nal_len;
            if (l > n->nallen - n->nalpos) { n->nalpos = n->nallen; continue; }
            int r = m264_decode_nal(n->vdec, n->vbuf + n->nalpos, l, f); n->nalpos += l;
            if (r == M264_FRAME) { n->pending = 1; return 1; }
            continue;
        }
        if (n->vsample < t->n) {
            if (n->frag && n->vcfg[n->vsample] != n->vcur) {
                if (n->hw) { HW_FLUSH(n); if (HW_NEXT(n, f)) return 1; }
                else if (m264_flush(n->vdec, f) == M264_FRAME) return 1;
                if (!video_reset(n)) return 0;
            }
            const mmp4_sample *s = &t->s[n->vsample++];
            if (s->size > MAX_SAMPLE || !grow(&n->vbuf, &n->vcap, s->size) || !src_read(n, s->off, n->vbuf, s->size)) return 0;
            if (n->hw) {
                if (HW_FEED(n, n->vbuf, s->size, t->nal_len, s->sync) < 0) {
                    size_t b = n->vsample - 1; while (b > 0 && !t->s[b].sync) b--;
                    n->hw_off = 1; n->vsample = b; if (!video_reset(n)) return 0;
                    n->vout = video_rank(n, b);
                }
                continue;
            }
            n->nalpos = 0; n->nallen = s->size; continue;
        }
        if (n->frag && !n->ended) return 0;
        if (n->hw) { HW_FLUSH(n); if (HW_NEXT(n, f)) return 1; n->drained = 1; return 0; }
        if (m264_flush(n->vdec, f) == M264_FRAME) return 1;
        n->drained = 1; return 0;
    }
}
static int keep_picture(native *n, const m264_frame *f) {
    if (f->width <= 0 || f->height <= 0 || f->width > MAX_W || (long)f->width * f->height > MAX_PIXELS) return 0;
    int cw = (f->width + 1) / 2, ch = (f->height + 1) / 2;
    if (f->width != n->yw || f->height != n->yh) { uint8_t *q = realloc(n->yuv, (size_t)f->width * f->height + 2 * (size_t)cw * ch); if (!q) return 0; n->yuv = q; n->yw = f->width; n->yh = f->height; }
    uint8_t *d = n->yuv;
    for (int y = 0; y < f->height; y++, d += f->width) memcpy(d, f->plane[0] + (size_t)y * f->stride[0], (size_t)f->width);
    for (int p = 1; p < 3; p++) for (int y = 0; y < ch; y++, d += cw) memcpy(d, f->plane[p] + (size_t)y * f->stride[p], (size_t)cw);
    int matrix = -1, full = 0; if (n->vdec) m264_get_color_info(n->vdec, &matrix, &full);
    n->matrix = matrix == M264_MATRIX_BT709 || (matrix == M264_MATRIX_UNSPECIFIED && f->height >= 720); n->full = full == 1;
    n->dirty = 1; return 1;
}
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define PIX(r, g, b) ((uint32_t)(r) << 24 | (uint32_t)(g) << 16 | (uint32_t)(b) << 8 | 255u)
#else
#define PIX(r, g, b) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | 255u << 24)
#endif
static void to_rgba(native *n, int w, int h) {
    int cw = (n->yw + 1) / 2;
    const uint8_t *Y = n->yuv, *U = Y + (size_t)n->yw * n->yh, *V = U + (size_t)cw * ((n->yh + 1) / 2);
    int yk = n->full ? 256 : 298, yo = n->full ? 0 : 16;
    int rv = n->matrix ? (n->full ? 403 : 459) : (n->full ? 359 : 409), gu = n->matrix ? (n->full ? 48 : 55) : (n->full ? 88 : 100);
    int gv = n->matrix ? (n->full ? 120 : 136) : (n->full ? 183 : 208), bu = n->matrix ? (n->full ? 475 : 541) : (n->full ? 454 : 516);
    uint32_t xstep = (uint32_t)(((uint64_t)n->yw << 16) / (unsigned)w), ystep = (uint32_t)(((uint64_t)n->yh << 16) / (unsigned)h);
    if (n->xmap_w != w || n->xmap_src != n->yw) {
        uint32_t *m = realloc(n->xmap, (size_t)w * sizeof *m); if (!m) return;
        n->xmap = m; n->xmap_w = w; n->xmap_src = n->yw;
        uint32_t fx = xstep / 2;
        for (int x = 0; x < w; x++, fx += xstep) { uint32_t sx = fx >> 16; if (sx >= (uint32_t)n->yw) sx = (uint32_t)n->yw - 1; m[x] = sx; }
    }
    int32_t ty[256], trv[256], tgu[256], tgv[256], tbu[256]; uint8_t clip[1024];
    for (int i = 0; i < 256; i++) { ty[i] = (i - yo) * yk + 128 + (384 << 8); trv[i] = rv * (i - 128); tgu[i] = -gu * (i - 128); tgv[i] = -gv * (i - 128); tbu[i] = bu * (i - 128); }
    for (int i = 0; i < 1024; i++) clip[i] = (uint8_t)(i < 384 ? 0 : i > 384 + 255 ? 255 : i - 384);
    const uint32_t *xm = n->xmap; uint32_t last_sy = UINT32_MAX;
    for (int y = 0; y < h; y++) {
        uint32_t sy = (uint32_t)(((uint64_t)y * ystep + ystep / 2) >> 16); if (sy >= (uint32_t)n->yh) sy = (uint32_t)n->yh - 1;
        uint32_t *d = (uint32_t *)(void *)(n->rgba + (size_t)y * w * 4);
        if (sy == last_sy) { memcpy(d, d - w, (size_t)w * 4); continue; }
        last_sy = sy;
        const uint8_t *ly = Y + (size_t)sy * n->yw, *lu = U + (size_t)(sy / 2) * cw, *lv = V + (size_t)(sy / 2) * cw;
        for (int x = 0; x < w; x++) {
            uint32_t sx = xm[x], cx = sx >> 1; int u = lu[cx], v = lv[cx]; int32_t c = ty[ly[sx]];
            d[x] = PIX(clip[(c + trv[v]) >> 8], clip[(c + tgu[u] + tgv[v]) >> 8], clip[(c + tbu[u]) >> 8]);
        }
    }
}
static void video_seek(native *n, double t, int back) {
    const mmp4_track *tr = n->vt; if (!tr->n) return; size_t best = 0; double first = n->frag ? 0 : (double)tr->s[0].cts / tr->timescale;
    for (size_t i = 0; i < tr->n; i++) { if (tr->s[i].sync && (double)tr->s[i].cts / tr->timescale - first <= t) best = i; }
    if (!back && best < n->vsample) return;
    double at = (double)tr->s[best].cts / tr->timescale - first; size_t rank = 0; while (rank < tr->n && n->pts[rank] < at - 1e-6) rank++;
    n->vsample = best; if (!video_reset(n)) return;
    n->vout = rank; n->have_shown = 0;
}
static const uint8_t *nv_frame(media *m, double t, int w, int h) {
    native *n = (native *)m; n->last_t = t;
    if (!n->vt || !n->vt->n || !(n->vdec || n->hw) || w <= 0 || h <= 0 || (long)w * h > MAX_PIXELS) return 0;
    if (n->have_shown && t < n->pts[n->shown] - 0.001) video_seek(n, t, 1);
    else if (n->have_shown ? t > n->pts[n->shown] + 1 : n->vout < n->vt->n && t > n->pts[n->vout] + 1) video_seek(n, t, 0);
    uint64_t began = plat_now_ms();
    for (int i = 0; i < 600 && !n->drained && n->vout < n->vt->n; i++) {
        if (n->have_shown && n->pts[n->vout] > t + 0.001) break;
        if (n->have_shown && i > 0 && plat_now_ms() - began > 30) break;
        m264_frame f; if (!video_next(n, &f)) break;
        size_t k = n->vout++;
        if (n->vout < n->vt->n && n->pts[n->vout] <= t + 0.001) continue;
        if (keep_picture(n, &f)) { n->shown = k; n->have_shown = 1; }
    }
    if (!n->have_shown) return 0;
    if (w != n->rw || h != n->rh) { uint8_t *q = realloc(n->rgba, (size_t)w * h * 4); if (!q) return 0; n->rgba = q; n->rw = w; n->rh = h; n->dirty = 1; }
    if (n->dirty) { to_rgba(n, w, h); n->dirty = 0; }
    return n->rgba;
}

static const uint16_t mp3_kbps[15] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
static const uint16_t mp3_rate[3] = { 44100, 48000, 32000 };
static uint32_t mp3_header(const uint8_t *h, uint32_t *rate, uint32_t *kbps) {
    if (h[0] != 0xff || (h[1] & 0xfe) != 0xfa) return 0;
    int br = h[2] >> 4, sr = (h[2] >> 2) & 3; if (br < 1 || br > 14 || sr == 3) return 0;
    if (rate) *rate = mp3_rate[sr]; if (kbps) *kbps = mp3_kbps[br];
    return 144u * mp3_kbps[br] * 1000u / mp3_rate[sr] + ((h[2] >> 1) & 1);
}
static uint32_t adts_header(const uint8_t *h) {
    if (h[0] != 0xff || (h[1] & 0xf6) != 0xf0 || ((h[2] >> 2) & 15) > 12) return 0;
    uint32_t len = (uint32_t)(h[3] & 3) << 11 | (uint32_t)h[4] << 3 | h[5] >> 5;
    return len > ((h[1] & 1) ? 7u : 9u) ? len : 0;
}
static uint32_t next_frame(native *n) {
    uint8_t h[7];
    for (int skip = 0; skip < 65536; skip++, n->apos_byte++) {
        if (!src_read(n, n->apos_byte, h, n->kind == K_MP3 ? 4 : 7)) return 0;
        uint32_t len = n->kind == K_MP3 ? mp3_header(h, 0, 0) : adts_header(h);
        if (!len) continue;
        if (!grow(&n->abuf, &n->acap, len) || !src_read(n, n->apos_byte, n->abuf, len)) return 0;
        n->apos_byte += len; return len;
    }
    return 0;
}
static void downmix(native *n, int frames, int ch) {
    for (int i = 0; i < frames; i++) {
        const int16_t *s = n->pcm + (size_t)i * ch; int l = s[0], r = s[ch > 1 ? 1 : 0];
        if (ch > 2) { l = s[1] + s[0] * 7 / 10; r = s[2] + s[0] * 7 / 10; }
        n->st[2 * i] = (int16_t)(l < -32768 ? -32768 : l > 32767 ? 32767 : l); n->st[2 * i + 1] = (int16_t)(r < -32768 ? -32768 : r > 32767 ? 32767 : r);
    }
    n->st_n = frames;
}
static int audio_block(native *n) {
    for (int tries = 0; tries < 64; tries++) {
        if (n->kind == K_MP4) {
            if (!n->at || n->asample >= n->at->n) return 0;
            if (n->frag && n->acfg[n->asample] != n->acur) { n->acur = n->acfg[n->asample]; maac_set_asc(n->adec, n->cfgs[n->acur].extra, n->cfgs[n->acur].extra_size); n->rate = (uint32_t)maac_get_info(n->adec)->sample_rate; }
            const mmp4_sample *s = &n->at->s[n->asample++];
            if (s->size > 65536 || !grow(&n->abuf, &n->acap, s->size + 1)) return 0;
            if (n->frag ? !ext_read(&n->asrc, s->off, n->abuf, s->size) : !src_read(n, s->off, n->abuf, s->size)) return 0;
            int got = maac_decode(n->adec, n->abuf, s->size, n->pcm); if (got <= 0 || got > 1152) continue;
            int ch = maac_get_info(n->adec)->channels; if (ch < 1 || ch > MAAC_MAX_CHANNELS) return 0;
            downmix(n, got, ch); return 1;
        }
        uint32_t len = next_frame(n); if (!len) return 0;
        if (n->kind == K_MP3) {
            if (!pdmp3_frame_opaque(n->mp3, n->abuf, len, n->st)) continue;
            n->st_n = 1152; return 1;
        }
        const uint8_t *raw; size_t rawn, pos = 0; int sr, cc;
        if (!maac_adts_next(n->abuf, len, &pos, &raw, &rawn, &sr, &cc)) continue;
        if (maac_set_config(n->adec, sr, cc)) return 0;
        int got = maac_decode(n->adec, raw, rawn, n->pcm); if (got <= 0 || got > 1152) continue;
        n->rate = (uint32_t)maac_get_info(n->adec)->sample_rate; int ch = maac_get_info(n->adec)->channels; if (ch < 1 || ch > MAAC_MAX_CHANNELS) return 0;
        downmix(n, got, ch); return 1;
    }
    return 0;
}
static int nv_audio(media *m, int16_t *out, int frames) {
    native *n = (native *)m; int done = 0;
    if (n->kind == K_MP4 && !n->at) return 0;
    while (done < frames) {
        if (n->st_pos >= n->st_n) { n->st_pos -= n->st_n; if (!audio_block(n)) { n->st_n = 0; break; } continue; }
        double step = (double)n->rate / MEDIA_RATE; if (step <= 0 || step > 8) break;
        int i = (int)n->st_pos, j = i + 1 < n->st_n ? i + 1 : i; double f = n->st_pos - i;
        out[2 * done] = (int16_t)(n->st[2 * i] + (n->st[2 * j] - n->st[2 * i]) * f);
        out[2 * done + 1] = (int16_t)(n->st[2 * i + 1] + (n->st[2 * j + 1] - n->st[2 * i + 1]) * f);
        done++; n->st_pos += step;
    }
    n->clock += (double)done / MEDIA_RATE; return done;
}
static void nv_seek(media *m, double t) {
    native *n = (native *)m; n->st_n = 0; n->st_pos = 0; n->clock = t < 0 ? 0 : t;
    if (n->kind == K_MP4) { if (!n->at || !n->at->n) return; size_t i = 0; while (i + 1 < n->at->n && (double)n->at->s[i + 1].dts / n->at->timescale <= t) i++; n->asample = i; return; }
    n->apos_byte = n->data_start + (uint64_t)((t < 0 ? 0 : t) * n->bitrate * 125.0);
    if (n->kind == K_MP3) { free(n->mp3); n->mp3 = pdmp3_new_stream(); }
}
static double nv_pos(const media *m) { return ((const native *)m)->clock; }
static void nv_info(const media *m, int *w, int *h, double *duration, int *has_video, int *has_audio) {
    const native *n = (const native *)m; *w = n->w; *h = n->h; *duration = n->duration; *has_video = n->vt != 0; *has_audio = n->kind != K_MP4 || n->at != 0;
}
static void nv_close(media *m) {
    native *n = (native *)m; if (!n) return;
    m264_free(n->vdec); if (n->hw) HW_CLOSE(n); maac_free(n->adec); free(n->mp3); mmp4_close(&n->mp4);
    free(n->moov); free(n->vbuf); free(n->abuf); free(n->pts); free(n->yuv); free(n->rgba); free(n->xmap); free(n);
}
static const media_ops native_ops = { nv_close, nv_info, nv_frame, nv_audio, nv_seek, nv_pos };
void native_prepare(native *n) { n->base.ops = &native_ops; }
void native_free(native *n) { if (n) nv_close(&n->base); }
int  native_video_setup(native *n) { n->base.ops = &native_ops; return video_reset(n); }
void native_video_seek(native *n, double t, int back) { video_seek(n, t, back); }

static int raw_audio_open(native *n, const uint8_t *head) {
    uint64_t start = 0;
    if (!memcmp(head, "ID3", 3)) { start = 10 + ((uint64_t)(head[6] & 127) << 21 | (head[7] & 127) << 14 | (head[8] & 127) << 7 | (head[9] & 127)); if (head[5] & 0x10) start += 10; }
    uint8_t h[4]; if (!src_read(n, start, h, 4)) return 0;
    uint32_t len, rate = 0, kbps = 0;
    if ((len = mp3_header(h, &rate, &kbps))) {
        uint8_t next[4]; if (src_read(n, start + len, next, 4) && !mp3_header(next, 0, 0) && memcmp(next, "TAG", 3)) return 0;
        n->kind = K_MP3; n->rate = rate; n->bitrate = kbps; n->data_start = n->apos_byte = start; n->mp3 = pdmp3_new_stream(); if (!n->mp3) return 0;
        if (n->src.size > 0) n->duration = (double)((uint64_t)n->src.size - start) / (kbps * 125.0);
        uint8_t x[192]; uint32_t side = (h[3] >> 6) == 3 ? 17 : 32;
        if (src_read(n, start + 4 + side, x, 12) && (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4)) && (be32(x + 4) & 1)) {
            n->duration = (double)be32(x + 8) * 1152 / rate; if (n->src.size > 0 && n->duration > 0) n->bitrate = (uint32_t)((double)((uint64_t)n->src.size - start) / n->duration / 125.0); }
        return 1;
    }
    uint8_t a[7]; if (!src_read(n, start, a, 7) || !(len = adts_header(a))) return 0;
    n->kind = K_ADTS; n->data_start = n->apos_byte = start; n->adec = maac_new(); if (!n->adec) return 0;
    if (!audio_block(n)) return 0;
    n->bitrate = (uint32_t)((double)len * 8 * n->rate / 1024 / 1000); if (n->src.size > 0 && n->bitrate) n->duration = (double)((uint64_t)n->src.size - start) / (n->bitrate * 125.0);
    n->apos_byte = start; n->st_n = 0; return 1;
}
media *native_open(const media_source *src) {
    native *n = calloc(1, sizeof *n); if (!n) return 0;
    n->base.ops = &native_ops; n->src = *src;
    uint8_t head[12]; if (!src_read(n, 0, head, 12)) { free(n); return 0; }
    int ok = !memcmp(head + 4, "ftyp", 4) || !memcmp(head + 4, "moov", 4) || !memcmp(head + 4, "mdat", 4) ? (n->kind = K_MP4, mp4_open_native(n)) : raw_audio_open(n, head);
    if (!ok) { nv_close(&n->base); return 0; }
    return &n->base;
}
int native_can_play(const char *mime) {
    static const char *const types[] = { "video/mp4", "audio/mp4", "audio/mpeg", "audio/mp3", "audio/aac", "audio/x-m4a", "video/x-m4v" };
    for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
        size_t l = strlen(types[i]); if (strncasecmp(mime, types[i], l) || (mime[l] && mime[l] != ';')) continue;
        const char *c = strstr(mime + l, "codecs="); if (!c) return 1;
        c += 7; if (*c == '"' || *c == '\'') c++;
        while (*c && *c != '"' && *c != '\'') {
            while (*c == ' ' || *c == ',') c++;
            if (strncasecmp(c, "avc1", 4) && strncasecmp(c, "avc3", 4) && strncasecmp(c, "mp4a", 4) && strncasecmp(c, "mp3", 3)) return 0;
            while (*c && *c != ',' && *c != '"' && *c != '\'') c++;
        }
        return 2;
    }
    return 0;
}
