#include "hwdec.h"
#include <coreinit/cache.h>
#include <h264/decode.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#define ALIGN(v, a) (((v) + (a) - 1) & ~((a) - 1))
#define QN 8
#define MIN_OUTPUTS_AFTER 60

typedef struct { uint8_t *nv; int w, h; } slot;

struct whd {
    void *mem, *fb;
    uint32_t mem_size;
    uint8_t *hdr, *bs, *plane;
    size_t hdr_len, bs_cap, plane_cap;
    slot q[QN];
    int qr, qn, outs, fed, failed, opened;
    int64_t ts;
};

static whd *active;
static long total_outputs, total_opens;
long whd_stats(int which) { return which ? total_opens : total_outputs; }
static int in_use;

static void on_output(H264DecodeOutput *out)
{
    whd *h = active;
    if (!h) return;
    for (int i = 0; i < out->frameCount; i++) {
        H264DecodeResult *r = out->decodeResults[i];
        if (!r || r->status < 1 || !r->framebuffer) continue;
        int w = r->width - r->cropLeft - r->cropRight, ht = r->height - r->cropTop - r->cropBottom;
        if (!r->cropEnableFlag) { w = r->width; ht = r->height; }
        int cl = r->cropEnableFlag ? r->cropLeft & ~1 : 0, ct = r->cropEnableFlag ? r->cropTop & ~1 : 0;
        w &= ~1; ht &= ~1;
        if (w <= 0 || ht <= 0 || h->qn == QN) continue;
        const uint8_t *y = (const uint8_t *)r->framebuffer, *uv = y + (size_t)r->nextLine * r->height;
        DCInvalidateRange(r->framebuffer, (uint32_t)r->nextLine * r->height * 3 / 2);
        slot *s = &h->q[(h->qr + h->qn) % QN];
        size_t need = (size_t)w * ht * 3 / 2;
        uint8_t *g = realloc(s->nv, need);
        if (!g) continue;
        s->nv = g; s->w = w; s->h = ht;
        for (int row = 0; row < ht; row++) memcpy(s->nv + (size_t)row * w, y + (size_t)(ct + row) * r->nextLine + cl, (size_t)w);
        for (int row = 0; row < ht / 2; row++) memcpy(s->nv + (size_t)w * ht + (size_t)row * w, uv + (size_t)(ct / 2 + row) * r->nextLine + cl, (size_t)w);
        h->qn++; h->outs++; total_outputs++;
    }
}

static int build_header(whd *h, const uint8_t *e, size_t es)
{
    size_t pos = 6, out = 0;
    h->hdr = malloc(es + 32);
    if (!h->hdr) return -1;
    for (int pass = 0; pass < 2; pass++) {
        unsigned n = pass == 0 ? (e[5] & 31) : (pos < es ? e[pos++] : 0);
        for (unsigned i = 0; i < n; i++) {
            if (es - pos < 2) return -1;
            size_t len = ((size_t)e[pos] << 8) | e[pos + 1]; pos += 2;
            if (!len || len > es - pos || out + 4 + len > es + 32) return -1;
            h->hdr[out++] = 0; h->hdr[out++] = 0; h->hdr[out++] = 0; h->hdr[out++] = 1;
            memcpy(h->hdr + out, e + pos, len); out += len; pos += len;
        }
    }
    h->hdr_len = out;
    return 0;
}

void whd_close(whd *h)
{
    if (!h) return;
    if (h->opened) { H264DECFlush(h->mem); H264DECEnd(h->mem); H264DECClose(h->mem); }
    if (active == h) active = NULL;
    if (h->opened || h->mem) in_use = 0;
    for (int i = 0; i < QN; i++) free(h->q[i].nv);
    free(h->mem); free(h->fb); free(h->hdr); free(h->bs); free(h->plane);
    free(h);
}

whd *whd_open(const uint8_t *e, size_t es, int width, int height)
{
    int w = (int)ALIGN((unsigned)width, 16), ht = (int)ALIGN((unsigned)height, 16), profile, level;
    if (in_use || !e || es < 7 || e[0] != 1) return NULL;
    profile = e[1]; level = e[3];
    if ((profile != 66 && profile != 77 && profile != 100) || w > 1920 || ht > 1088 || w < 16 || ht < 16) return NULL;
    whd *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    if (build_header(h, e, es) < 0) goto fail;
    if (H264DECMemoryRequirement(profile, level, w, ht, &h->mem_size) != H264_ERROR_OK) goto fail;
    h->mem = memalign(0x100, h->mem_size);
    h->fb = memalign(0x100, (size_t)ALIGN((unsigned)w, 256) * (ht + 32) * 3 / 2 + 0x2000);
    if (!h->mem || !h->fb) goto fail;
    memset(h->mem, 0, h->mem_size);
    in_use = 1;
    if (H264DECInitParam((int32_t)h->mem_size, h->mem) != H264_ERROR_OK) goto fail;
    if (H264DECSetParam_FPTR_OUTPUT(h->mem, on_output) != H264_ERROR_OK) goto fail;
    if (H264DECSetParam_OUTPUT_PER_FRAME(h->mem, 1) != H264_ERROR_OK) goto fail;
    if (H264DECCheckMemSegmentation(h->mem, h->mem_size) != H264_ERROR_OK) goto fail;
    if (H264DECOpen(h->mem) != H264_ERROR_OK) goto fail;
    if (H264DECBegin(h->mem) != H264_ERROR_OK) { H264DECClose(h->mem); goto fail; }
    h->opened = 1; total_opens++;
    return h;
fail:
    whd_close(h);
    return NULL;
}

int whd_feed(whd *h, const uint8_t *sample, size_t size, int nal_len, int sync)
{
    size_t need = size + size / 2 + 64 + h->hdr_len, out = 0, pos = 0;
    if (h->failed) return -1;
    if (need > h->bs_cap) {
        free(h->bs);
        h->bs = memalign(0x40, need);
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
    DCFlushRange(h->bs, (uint32_t)out);
    active = h;
    if (H264DECSetBitstream(h->mem, h->bs, (uint32_t)out, (double)h->ts++) != H264_ERROR_OK) { h->failed = 1; return -1; }
    H264DECExecute(h->mem, h->fb);
    if (++h->fed > MIN_OUTPUTS_AFTER && h->outs == 0) { h->failed = 1; return -1; }
    return 0;
}

void whd_flush(whd *h)
{
    active = h;
    if (h->opened) H264DECFlush(h->mem);
}

int whd_next(whd *h, m264_frame *f)
{
    if (!h->qn) return 0;
    slot *s = &h->q[h->qr];
    size_t cw = (size_t)s->w / 2, chh = (size_t)s->h / 2, total = (size_t)s->w * s->h + 2 * cw * chh;
    if (total > h->plane_cap) {
        uint8_t *g = realloc(h->plane, total);
        if (!g) return 0;
        h->plane = g; h->plane_cap = total;
    }
    memcpy(h->plane, s->nv, (size_t)s->w * s->h);
    uint8_t *u = h->plane + (size_t)s->w * s->h, *v = u + cw * chh;
    const uint8_t *uv = s->nv + (size_t)s->w * s->h;
    for (size_t i = 0; i < cw * chh; i++) { u[i] = uv[2 * i]; v[i] = uv[2 * i + 1]; }
    f->width = s->w; f->height = s->h;
    f->plane[0] = h->plane; f->plane[1] = u; f->plane[2] = v;
    f->stride[0] = s->w; f->stride[1] = f->stride[2] = (int)cw;
    h->qr = (h->qr + 1) % QN; h->qn--;
    return 1;
}
