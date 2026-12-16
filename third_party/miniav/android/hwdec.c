#include "../wiiu/hwdec.h"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <stdlib.h>
#include <string.h>

#define QN 8
#define MIN_OUTPUTS_AFTER 90

typedef struct { uint8_t *i420; int w, h; } slot;

struct whd {
    AMediaCodec *codec;
    uint8_t *hdr, *bs, *plane;
    size_t hdr_len, bs_cap;
    slot q[QN];
    int qr, qn, outs, fed, failed, w, h, stride, sliceh, color, cl, ct, cw, ch;
    int64_t ts;
};

static long total_outputs, total_opens;
long whd_stats(int which) { return which ? total_opens : total_outputs; }

static int build_header(whd *h, const uint8_t *e, size_t es)
{
    size_t pos = 6, out = 0;
    if (es < 7) return -1;
    h->hdr = malloc(es + 32);
    if (!h->hdr) return -1;
    for (int pass = 0; pass < 2; pass++) {
        unsigned n = pass == 0 ? (e[5] & 31) : (pos < es ? e[pos++] : 0);
        for (unsigned i = 0; i < n; i++) {
            if (pos + 2 > es) return -1;
            size_t len = (size_t)e[pos] << 8 | e[pos + 1];
            pos += 2;
            if (len > es - pos) return -1;
            h->hdr[out++] = 0; h->hdr[out++] = 0; h->hdr[out++] = 0; h->hdr[out++] = 1;
            memcpy(h->hdr + out, e + pos, len);
            out += len; pos += len;
        }
    }
    h->hdr_len = out;
    return 0;
}

static void read_format(whd *h)
{
    AMediaFormat *f = AMediaCodec_getOutputFormat(h->codec);
    int32_t v, l = 0, t = 0, r = 0, b = 0;
    if (!f) return;
    h->color = 21; h->stride = 0; h->sliceh = 0;
    if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_WIDTH, &v)) h->w = v;
    if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_HEIGHT, &v)) h->h = v;
    if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_STRIDE, &v)) h->stride = v;
    if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &v)) h->sliceh = v;
    if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, &v)) h->color = v;
    h->cl = 0; h->ct = 0; h->cw = h->w; h->ch = h->h;
    if (AMediaFormat_getInt32(f, "crop-left", &l) && AMediaFormat_getInt32(f, "crop-top", &t) &&
        AMediaFormat_getInt32(f, "crop-right", &r) && AMediaFormat_getInt32(f, "crop-bottom", &b) && r >= l && b >= t) {
        h->cl = l; h->ct = t; h->cw = r - l + 1; h->ch = b - t + 1;
    }
    AMediaFormat_delete(f);
    if (!h->stride) h->stride = h->w;
    if (!h->sliceh) h->sliceh = h->h;
}

static void store(whd *h, const uint8_t *buf, size_t len)
{
    int w = h->cw & ~1, ht = h->ch & ~1, cl = h->cl & ~1, ct = h->ct & ~1;
    if (w <= 0 || ht <= 0 || h->qn == QN) return;
    size_t ysz = (size_t)h->stride * h->sliceh;
    if (h->color != 21 && h->color != 19) { h->failed = 1; return; }
    if (len < ysz + ysz / 2 || (size_t)(ct + ht) > (size_t)h->sliceh || (size_t)(cl + w) > (size_t)h->stride) return;
    slot *s = &h->q[(h->qr + h->qn) % QN];
    size_t need = (size_t)w * ht * 3 / 2;
    uint8_t *g = realloc(s->i420, need);
    if (!g) return;
    s->i420 = g; s->w = w; s->h = ht;
    for (int row = 0; row < ht; row++) memcpy(g + (size_t)row * w, buf + (size_t)(ct + row) * h->stride + cl, (size_t)w);
    uint8_t *u = g + (size_t)w * ht, *v = u + (size_t)(w / 2) * (ht / 2);
    if (h->color == 21) {
        const uint8_t *uv = buf + ysz;
        for (int row = 0; row < ht / 2; row++) {
            const uint8_t *src = uv + (size_t)(ct / 2 + row) * h->stride + cl;
            for (int x = 0; x < w / 2; x++) { u[(size_t)row * (w / 2) + x] = src[2 * x]; v[(size_t)row * (w / 2) + x] = src[2 * x + 1]; }
        }
    } else {
        size_t cs = (size_t)(h->stride / 2), csz = cs * (size_t)(h->sliceh / 2);
        const uint8_t *pu = buf + ysz, *pv = pu + csz;
        if (len < ysz + 2 * csz) return;
        for (int row = 0; row < ht / 2; row++) {
            memcpy(u + (size_t)row * (w / 2), pu + (size_t)(ct / 2 + row) * cs + cl / 2, (size_t)(w / 2));
            memcpy(v + (size_t)row * (w / 2), pv + (size_t)(ct / 2 + row) * cs + cl / 2, (size_t)(w / 2));
        }
    }
    h->qn++; h->outs++; total_outputs++;
}

static int drain(whd *h, int wait_us, int *eos)
{
    int got = 0;
    while (h->qn < QN) {
        AMediaCodecBufferInfo info;
        ssize_t i = AMediaCodec_dequeueOutputBuffer(h->codec, &info, wait_us);
        if (i == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) { read_format(h); continue; }
        if (i == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (i < 0) break;
        size_t cap = 0;
        uint8_t *buf = AMediaCodec_getOutputBuffer(h->codec, (size_t)i, &cap);
        if (buf && info.size > 0) {
            size_t off = (size_t)info.offset;
            if (off <= cap) store(h, buf + off, cap - off);
            got++;
        }
        if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM && eos) *eos = 1;
        AMediaCodec_releaseOutputBuffer(h->codec, (size_t)i, 0);
        wait_us = 0;
    }
    return got;
}

void whd_close(whd *h)
{
    if (!h) return;
    if (h->codec) { AMediaCodec_stop(h->codec); AMediaCodec_delete(h->codec); }
    for (int i = 0; i < QN; i++) free(h->q[i].i420);
    free(h->hdr); free(h->bs); free(h->plane); free(h);
}

whd *whd_open(const uint8_t *avcc, size_t avcc_size, int width, int height)
{
    whd *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    if (width <= 0 || height <= 0 || build_header(h, avcc, avcc_size) < 0) { whd_close(h); return NULL; }
    h->w = h->cw = width; h->h = h->ch = height; h->color = 21;
    h->codec = AMediaCodec_createDecoderByType("video/avc");
    if (!h->codec) { whd_close(h); return NULL; }
    AMediaFormat *f = AMediaFormat_new();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/avc");
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, width);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, height);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, 21);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 1 << 20);
    AMediaFormat_setBuffer(f, "csd-0", h->hdr, h->hdr_len);
    media_status_t st = AMediaCodec_configure(h->codec, f, NULL, NULL, 0);
    AMediaFormat_delete(f);
    if (st != AMEDIA_OK || AMediaCodec_start(h->codec) != AMEDIA_OK) { whd_close(h); return NULL; }
    total_opens++;
    return h;
}

static int put(whd *h, const uint8_t *data, size_t len, int64_t ts, uint32_t flags)
{
    for (int tries = 0; tries < 40; tries++) {
        ssize_t i = AMediaCodec_dequeueInputBuffer(h->codec, 5000);
        if (i >= 0) {
            size_t cap = 0;
            uint8_t *in = AMediaCodec_getInputBuffer(h->codec, (size_t)i, &cap);
            if (!in || len > cap) { AMediaCodec_queueInputBuffer(h->codec, (size_t)i, 0, 0, (uint64_t)ts, 0); return -1; }
            memcpy(in, data, len);
            return AMediaCodec_queueInputBuffer(h->codec, (size_t)i, 0, len, (uint64_t)ts, flags) == AMEDIA_OK ? 0 : -1;
        }
        drain(h, 0, NULL);
        if (h->qn == QN) return -1;
    }
    return -1;
}

int whd_feed(whd *h, const uint8_t *sample, size_t size, int nal_len, int sync)
{
    size_t need = size + size / 2 + 64 + h->hdr_len, out = 0, pos = 0;
    if (h->failed) return -1;
    if (need > h->bs_cap) {
        free(h->bs);
        h->bs = malloc(need);
        if (!h->bs) { h->bs_cap = 0; h->failed = 1; return -1; }
        h->bs_cap = need;
    }
    if (sync) { memcpy(h->bs, h->hdr, h->hdr_len); out = h->hdr_len; }
    while (pos < size) {
        size_t len = 0;
        if (size - pos < (size_t)nal_len) { h->failed = 1; return -1; }
        for (int k = 0; k < nal_len; k++) len = (len << 8) | sample[pos++];
        if (!len || len > size - pos || out + 4 + len > h->bs_cap) { h->failed = 1; return -1; }
        h->bs[out++] = 0; h->bs[out++] = 0; h->bs[out++] = 0; h->bs[out++] = 1;
        memcpy(h->bs + out, sample + pos, len); out += len; pos += len;
    }
    if (put(h, h->bs, out, h->ts++ * 1000, 0) < 0) { h->failed = 1; return -1; }
    drain(h, 0, NULL);
    if (h->failed) return -1;
    if (++h->fed > MIN_OUTPUTS_AFTER && h->outs == 0) { h->failed = 1; return -1; }
    return 0;
}

void whd_flush(whd *h)
{
    int eos = 0;
    if (h->failed || !h->codec) return;
    if (put(h, h->hdr, 0, h->ts++ * 1000, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) < 0) return;
    for (int i = 0; i < 100 && !eos && h->qn < QN; i++) drain(h, 5000, &eos);
}

int whd_next(whd *h, m264_frame *f)
{
    if (!h->qn && !h->failed) drain(h, 0, NULL);
    if (!h->qn) return 0;
    slot *s = &h->q[h->qr];
    free(h->plane);
    h->plane = malloc((size_t)s->w * s->h * 3 / 2);
    if (!h->plane) return 0;
    memcpy(h->plane, s->i420, (size_t)s->w * s->h * 3 / 2);
    f->width = s->w; f->height = s->h;
    f->plane[0] = h->plane; f->plane[1] = h->plane + (size_t)s->w * s->h; f->plane[2] = f->plane[1] + (size_t)(s->w / 2) * (s->h / 2);
    f->stride[0] = s->w; f->stride[1] = f->stride[2] = s->w / 2;
    h->qr = (h->qr + 1) % QN; h->qn--;
    return 1;
}
