#include "media_backend.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <libavutil/opt.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FORMATS "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,ogg,mp3,wav,flac,aac,mpeg,mpegts,mpegvideo,avi,flv"
#define MAX_PIXELS (4096 * 2304)

typedef struct {
    AVFormatContext *f; AVIOContext *io; AVCodecContext *c; AVPacket *pkt; int stream, eof;
    media_source src; int64_t pos;
} dec;
typedef struct {
    media base;
    dec v, a; struct SwsContext *sws; struct SwrContext *swr; AVFrame *next, *cur, *af;
    uint8_t *rgba; int rw, rh, sw, sh, w, h; double duration, cur_pts, next_pts, apos; int have_cur, have_next, dirty;
} ffm;

static int io_read(void *o, uint8_t *buf, int cap) {
    dec *d = o; if (d->src.size >= 0 && d->pos >= d->src.size) return AVERROR_EOF;
    int n = d->src.read(d->src.ctx, (uint64_t)d->pos, buf, cap); if (n < 0) return AVERROR(EIO); if (!n) return AVERROR_EOF;
    d->pos += n; return n;
}
static int64_t io_seek(void *o, int64_t off, int whence) {
    dec *d = o; if (whence == AVSEEK_SIZE) return d->src.size < 0 ? AVERROR(ENOSYS) : d->src.size;
    if ((whence & ~AVSEEK_FORCE) == SEEK_END && d->src.size < 0) return -1;
    whence &= ~AVSEEK_FORCE; int64_t at = whence == SEEK_CUR ? d->pos + off : whence == SEEK_END ? d->src.size + off : off;
    if (at < 0 || (d->src.size >= 0 && at > d->src.size)) return -1;
    d->pos = at; return at;
}
static int no_open(struct AVFormatContext *s, AVIOContext **pb, const char *url, int flags, AVDictionary **o) { (void)s; (void)pb; (void)url; (void)flags; (void)o; return AVERROR(EACCES); }
static void dec_close(dec *d) {
    avcodec_free_context(&d->c); av_packet_free(&d->pkt); avformat_close_input(&d->f);
    if (d->io) { av_freep(&d->io->buffer); avio_context_free(&d->io); }
}
static int dec_open(dec *d, const media_source *src, enum AVMediaType type) {
    memset(d, 0, sizeof *d); d->src = *src;
    uint8_t *buf = av_malloc(32768); if (!buf) return 0;
    d->io = avio_alloc_context(buf, 32768, 0, d, io_read, 0, io_seek); if (!d->io) { av_free(buf); return 0; }
    d->f = avformat_alloc_context(); if (!d->f) goto fail;
    d->f->pb = d->io; d->f->flags |= AVFMT_FLAG_CUSTOM_IO; d->f->io_open = no_open;
    AVDictionary *o = 0; av_dict_set(&o, "format_whitelist", FORMATS, 0); av_dict_set(&o, "protocol_whitelist", "none", 0);
    int e = avformat_open_input(&d->f, 0, 0, &o); av_dict_free(&o); if (e < 0) goto fail;
    if (avformat_find_stream_info(d->f, 0) < 0) goto fail;
    const AVCodec *codec = 0; d->stream = av_find_best_stream(d->f, type, -1, -1, &codec, 0);
    if (d->stream < 0 || !codec) goto fail;
    if (type == AVMEDIA_TYPE_VIDEO && (d->f->streams[d->stream]->disposition & AV_DISPOSITION_ATTACHED_PIC)) goto fail;
    d->c = avcodec_alloc_context3(codec); d->pkt = av_packet_alloc();
    if (!d->c || !d->pkt || avcodec_parameters_to_context(d->c, d->f->streams[d->stream]->codecpar) < 0) goto fail;
    d->c->max_pixels = MAX_PIXELS; d->c->thread_count = 2;
    if (avcodec_open2(d->c, codec, 0) < 0) goto fail;
    return 1;
fail:
    dec_close(d); memset(d, 0, sizeof *d); return 0;
}
static int dec_frame(dec *d, AVFrame *fr) {
    for (int guard = 0; guard < 4000; guard++) {
        int e = avcodec_receive_frame(d->c, fr); if (e >= 0) return 1;
        if (e != AVERROR(EAGAIN) || d->eof) return 0;
        if (av_read_frame(d->f, d->pkt) < 0) { d->eof = 1; avcodec_send_packet(d->c, 0); continue; }
        if (d->pkt->stream_index == d->stream) avcodec_send_packet(d->c, d->pkt);
        av_packet_unref(d->pkt);
    }
    return 0;
}
static double pts_of(const dec *d, const AVFrame *fr, double fallback) {
    const AVStream *s = d->f->streams[d->stream]; int64_t ts = fr->best_effort_timestamp; if (ts == AV_NOPTS_VALUE) return fallback;
    if (s->start_time != AV_NOPTS_VALUE) ts -= s->start_time;
    return (double)ts * av_q2d(s->time_base);
}
static void dec_seek(dec *d, double t) {
    const AVStream *s = d->f->streams[d->stream]; int64_t ts = (int64_t)(t / av_q2d(s->time_base)) + (s->start_time != AV_NOPTS_VALUE ? s->start_time : 0);
    if (av_seek_frame(d->f, d->stream, ts, AVSEEK_FLAG_BACKWARD) < 0) av_seek_frame(d->f, d->stream, 0, AVSEEK_FLAG_BYTE);
    avcodec_flush_buffers(d->c); d->eof = 0;
}
static const media_ops ff_ops;
static void ff_close(media *mm);
static media *open_with(ffm *m, const media_source *src) {
    av_log_set_level(AV_LOG_QUIET);
    int v = dec_open(&m->v, src, AVMEDIA_TYPE_VIDEO), a = dec_open(&m->a, src, AVMEDIA_TYPE_AUDIO);
    m->next = av_frame_alloc(); m->cur = av_frame_alloc(); m->af = av_frame_alloc();
    if ((!v && !a) || !m->next || !m->cur || !m->af) { ff_close(&m->base); return 0; }
    if (v) { m->w = m->v.c->width; m->h = m->v.c->height; if (m->w <= 0 || m->h <= 0 || (int64_t)m->w * m->h > MAX_PIXELS) { dec_close(&m->v); memset(&m->v, 0, sizeof m->v); m->w = m->h = 0; } }
    const AVFormatContext *f = m->v.f ? m->v.f : m->a.f; if (f && f->duration > 0) m->duration = (double)f->duration / AV_TIME_BASE;
    if (!m->v.f && !m->a.f) { ff_close(&m->base); return 0; }
    return &m->base;
}
media *ff_open(const media_source *src) {
    ffm *m = calloc(1, sizeof *m); if (!m) return 0; m->base.ops = &ff_ops;
    return open_with(m, src);
}
static void ff_close(media *mm) {
    ffm *m = (ffm *)mm;
    dec_close(&m->v); dec_close(&m->a); sws_freeContext(m->sws); swr_free(&m->swr); av_frame_free(&m->next); av_frame_free(&m->cur); av_frame_free(&m->af); free(m->rgba); free(m);
}
static void ff_info(const media *mm, int *w, int *h, double *duration, int *hv, int *ha) { const ffm *m = (const ffm *)mm; *w = m->w; *h = m->h; *duration = m->duration; *hv = m->v.f != 0; *ha = m->a.f != 0; }
static const uint8_t *ff_frame(media *mm, double t, int w, int h) {
    ffm *m = (ffm *)mm;
    if (!m->v.f || w <= 0 || h <= 0 || (int64_t)w * h > MAX_PIXELS) return 0;
    if (m->have_cur && (t < m->cur_pts - 0.001 || t > m->cur_pts + 3)) { dec_seek(&m->v, t); m->have_cur = m->have_next = 0; }
    for (int i = 0; i < 1000; i++) {
        if (!m->have_next) { if (!dec_frame(&m->v, m->next)) break; m->next_pts = pts_of(&m->v, m->next, m->have_cur ? m->cur_pts + 0.04 : 0); m->have_next = 1; }
        if (m->have_cur && m->next_pts > t + 0.001) break;
        AVFrame *x = m->cur; m->cur = m->next; m->next = x; m->cur_pts = m->next_pts; m->have_cur = 1; m->have_next = 0; m->dirty = 1; av_frame_unref(m->next);
    }
    if (!m->have_cur) return 0;
    if (w != m->rw || h != m->rh) { uint8_t *q = realloc(m->rgba, (size_t)w * (size_t)h * 4); if (!q) return 0; m->rgba = q; m->rw = w; m->rh = h; m->dirty = 1; }
    if (m->dirty) {
        m->sws = sws_getCachedContext(m->sws, m->cur->width, m->cur->height, (enum AVPixelFormat)m->cur->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, 0, 0, 0); if (!m->sws) return 0;
        uint8_t *dst[4] = { m->rgba, 0, 0, 0 }; int stride[4] = { w * 4, 0, 0, 0 };
        sws_scale(m->sws, (const uint8_t *const *)m->cur->data, m->cur->linesize, 0, m->cur->height, dst, stride); m->dirty = 0;
    }
    return m->rgba;
}
static int ff_audio(media *mm, int16_t *out, int frames) {
    ffm *m = (ffm *)mm;
    if (!m->a.f || frames <= 0) return 0;
    int done = 0;
    for (int guard = 0; done < frames && guard < 2000; guard++) {
        uint8_t *o = (uint8_t *)(out + done * 2);
        if (m->swr) { int got = swr_convert(m->swr, &o, frames - done, 0, 0); if (got > 0) { done += got; continue; } }
        if (!dec_frame(&m->a, m->af)) break;
        if (!m->swr) { AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            if (swr_alloc_set_opts2(&m->swr, &stereo, AV_SAMPLE_FMT_S16, MEDIA_RATE, &m->af->ch_layout, (enum AVSampleFormat)m->af->format, m->af->sample_rate, 0, 0) < 0 || swr_init(m->swr) < 0) { swr_free(&m->swr); av_frame_unref(m->af); break; } }
        int got = swr_convert(m->swr, &o, frames - done, (const uint8_t **)m->af->extended_data, m->af->nb_samples); av_frame_unref(m->af);
        if (got < 0) break;
        done += got;
    }
    m->apos += (double)done / MEDIA_RATE; return done;
}
static void ff_seek(media *mm, double t) { ffm *m = (ffm *)mm; if (!m->a.f) return; dec_seek(&m->a, t); swr_free(&m->swr); m->apos = t; }
static double ff_pos(const media *mm) { return ((const ffm *)mm)->apos; }
static const media_ops ff_ops = { ff_close, ff_info, ff_frame, ff_audio, ff_seek, ff_pos };
int ff_can_play(const char *mime) {
    static const char *const yes[] = { "video/mp4", "video/webm", "video/ogg", "audio/mpeg", "audio/mp3", "audio/ogg", "audio/wav", "audio/x-wav", "audio/mp4", "audio/webm", "audio/flac", "audio/aac", "video/x-flv", "application/ogg" };
    for (size_t i = 0; i < sizeof yes / sizeof *yes; i++) { size_t l = strlen(yes[i]); if (!strncasecmp(mime, yes[i], l) && (!mime[l] || mime[l] == ';')) return mime[l] ? 2 : 1; }
    return 0;
}
