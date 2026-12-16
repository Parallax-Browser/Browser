#include "player.h"
#include "m264.h"
#include "maac.h"
#include "mmp4.h"
#include "../wii/audio_mix.h"
#include "../wii/vsync.h"
#include <coreinit/thread.h>
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <coreinit/cache.h>
#include <h264/decode.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define FQ 6
#define AUDIO_SAMPLE_MAX 8192
#define VIDEO_SAMPLE_MAX (1u << 20)
#define RING 16384
#define STACK_VIDEO (512u << 10)
#define STACK_AUDIO (128u << 10)
#define ALIGN(v, a) (((v) + (a) - 1) & ~((a) - 1))

typedef struct { OSThread t; void *stack; int on; } thr;
typedef struct { uint32_t *px; double pts; } fslot;

static wiiu_source src;
static OSMutex src_mu, q_mu;
static const char *play_error = "";
static const char *decoder_name = "";
static int running, paused, started, allow_hw, cw, ch;
static double duration, base_time;
static uint64_t clock_since, paused_at;
static mmp4 file;
static uint8_t *moov;
static const mmp4_track *vt, *at;
static int64_t *pts;
static uint8_t *skipped;
static fslot fq[FQ];
static int fq_r, fq_w, fq_n;
static uint32_t *shown;
static volatile int quit_threads, v_done, v_failed;
static thr video_thr, audio_thr;
static size_t first_sample, first_rank;
static int64_t from_ticks;

static int thr_start(thr *t, OSThreadEntryPointFn fn, uint32_t stack, int prio)
{
    t->stack = memalign(32, stack);
    if (!t->stack) return -1;
    if (!OSCreateThread(&t->t, fn, 0, NULL, (uint8_t *)t->stack + stack, stack, prio, OS_THREAD_ATTRIB_AFFINITY_ANY)) { free(t->stack); return -1; }
    OSResumeThread(&t->t);
    t->on = 1;
    return 0;
}
static void thr_join(thr *t)
{
    int r;
    if (!t->on) return;
    OSJoinThread(&t->t, &r);
    free(t->stack);
    t->on = 0;
}

const char *wiiu_player_error(void) { return play_error; }
const char *wiiu_player_decoder(void) { return decoder_name; }
static uint64_t audio_played_total(void);
long wiiu_player_audio_played(void) { return (long)audio_played_total(); }

static int source_read(uint64_t off, void *dst, uint32_t len)
{
    int ok;
    OSLockMutex(&src_mu);
    ok = src.read(src.ctx, off, dst, len);
    OSUnlockMutex(&src_mu);
    return ok;
}

static double seconds_of(int64_t tick) { return (double)(tick - pts[0]) / vt->timescale; }

double wiiu_player_time(void)
{
    double t = base_time;
    if (!running) return 0;
    if (started) t += (double)OSTicksToMilliseconds((paused ? paused_at : OSGetSystemTime()) - clock_since) / 1000.0;
    return duration > 0 && t > duration ? duration : t;
}
double wiiu_player_duration(void) { return duration; }
int wiiu_player_paused(void) { return paused; }
int wiiu_player_buffering(void) { return running && !started; }

static int g_lay_x, g_lay_y, g_lay_w, g_lay_h, g_lay_src_w, g_lay_src_h;
static uint16_t *g_colmap;

static void convert(fslot *s, const uint8_t *y, int ys, const uint8_t *pu, const uint8_t *pv, int ustep, int us, int w, int h, int bt709, int full)
{
    int dy;
    if (g_lay_src_w != w || g_lay_src_h != h) {
        int sw = cw, sh = (int)((long)h * cw / w);
        if (sh > ch) { sh = ch; sw = (int)((long)w * ch / h); }
        g_lay_w = sw; g_lay_h = sh; g_lay_x = (cw - sw) / 2; g_lay_y = (ch - sh) / 2; g_lay_src_w = w; g_lay_src_h = h;
        free(g_colmap);
        g_colmap = malloc((size_t)(sw ? sw : 1) * sizeof *g_colmap);
        for (int x = 0; g_colmap && x < sw; x++) g_colmap[x] = (uint16_t)((long)x * w / sw);
        for (int i = 0; i < FQ; i++) memset(fq[i].px, 0, (size_t)cw * ch * 4);
        memset(shown, 0, (size_t)cw * ch * 4);
    }
    if (!g_colmap) return;
    int cr = bt709 ? 459 : 409, cgu = bt709 ? 55 : 100, cgv = bt709 ? 136 : 208, cb = bt709 ? 541 : 516;
    for (dy = 0; dy < g_lay_h; dy++) {
        int sy = (int)((long)dy * h / g_lay_h);
        const uint8_t *yr = y + (size_t)sy * ys, *ur = pu + (size_t)(sy >> 1) * us, *vr = pv + (size_t)(sy >> 1) * us;
        uint32_t *d = s->px + (size_t)(g_lay_y + dy) * cw + g_lay_x;
        for (int x = 0; x < g_lay_w; x++) {
            int sx = g_colmap[x], cx = (sx >> 1) * ustep;
            int Y = full ? yr[sx] * 298 / 256 + 16 : yr[sx], U = ur[cx] - 128, V = vr[cx] - 128;
            int c = 298 * (Y - 16);
            int r = (c + cr * V + 128) >> 8, g = (c - cgu * U - cgv * V + 128) >> 8, b = (c + cb * U + 128) >> 8;
            r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
            d[x] = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
        }
    }
}

static int slot_wait(void)
{
    while (!quit_threads) {
        OSLockMutex(&q_mu);
        int room = fq_n < FQ;
        OSUnlockMutex(&q_mu);
        if (room) return 1;
        OSSleepTicks(OSMillisecondsToTicks(4));
    }
    return 0;
}
static void slot_commit(double at_s)
{
    OSLockMutex(&q_mu);
    fq[fq_w].pts = at_s;
    fq_w = (fq_w + 1) % FQ;
    fq_n++;
    OSUnlockMutex(&q_mu);
}

static int push_planar(const uint8_t *y, int ys, const uint8_t *pu, const uint8_t *pv, int ustep, int us, int w, int h, int bt709, int full, int64_t at_ticks)
{
    double at_s = seconds_of(at_ticks);
    if (at_ticks < from_ticks) return 0;
    if (started && at_s < wiiu_player_time() - 0.15) return 0;
    if (!slot_wait()) return -1;
    convert(&fq[fq_w], y, ys, pu, pv, ustep, us, w, h, bt709, full);
    slot_commit(at_s);
    return 0;
}

static char dbg[160];
const char *wiiu_player_hw_status(void) { return dbg; }
static struct {
    void *mem, *fb;
    uint32_t mem_size;
    int on, outs, bt709;
    size_t rank;
} hw;

static void hw_output(H264DecodeOutput *out)
{
    for (int i = 0; i < out->frameCount; i++) {
        H264DecodeResult *r = out->decodeResults[i];
        if (!r || r->status < 1 || !r->framebuffer) continue;
        int w = r->width - r->cropLeft - r->cropRight, h = r->height - r->cropTop - r->cropBottom;
        if (!r->cropEnableFlag) { w = r->width; h = r->height; }
        const uint8_t *y = (const uint8_t *)r->framebuffer, *uv = y + (size_t)r->nextLine * r->height;
        int cl = r->cropEnableFlag ? r->cropLeft & ~1 : 0, ct = r->cropEnableFlag ? r->cropTop & ~1 : 0;
        DCInvalidateRange(r->framebuffer, (uint32_t)r->nextLine * r->height * 3 / 2);
        hw.outs++;
        push_planar(y + (size_t)ct * r->nextLine + cl, r->nextLine, uv + (size_t)(ct >> 1) * r->nextLine + cl, uv + (size_t)(ct >> 1) * r->nextLine + cl + 1, 2, r->nextLine, w, h, hw.bt709, 0, (int64_t)r->timestamp);
    }
}

static void hw_close(void)
{
    if (hw.on) { H264DECFlush(hw.mem); H264DECEnd(hw.mem); H264DECClose(hw.mem); }
    free(hw.mem); free(hw.fb);
    memset(&hw, 0, sizeof hw);
}
static int hw_open(void)
{
    const uint8_t *e = vt->extra;
    int profile, level, w = (int)ALIGN((unsigned)vt->width, 16), h = (int)ALIGN((unsigned)vt->height, 16);
    memset(&hw, 0, sizeof hw);
    dbg[0] = 0;
    if (!allow_hw || !e || vt->extra_size < 7 || e[0] != 1) { snprintf(dbg, sizeof dbg, "hw off or no avcC"); return -1; }
    profile = e[1]; level = e[3];
    if ((profile != 66 && profile != 77 && profile != 100) || w > 1920 || h > 1088) { snprintf(dbg, sizeof dbg, "hw: unsupported profile %d or size", profile); return -1; }
    { int e0 = (int)H264DECMemoryRequirement(profile, level, w, h, &hw.mem_size); if (e0 != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: memory requirement error %d", e0); return -1; } }
    hw.mem = memalign(0x100, hw.mem_size);
    hw.fb = memalign(0x100, (size_t)ALIGN((unsigned)w, 256) * (h + 32) * 3 / 2 + 0x2000);
    if (!hw.mem || !hw.fb) goto fail;
    memset(hw.mem, 0, hw.mem_size);
    if (H264DECInitParam((int32_t)hw.mem_size, hw.mem) != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: InitParam failed"); goto fail; }
    if (H264DECSetParam_FPTR_OUTPUT(hw.mem, hw_output) != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: SetParam fptr failed"); goto fail; }
    if (H264DECSetParam_OUTPUT_PER_FRAME(hw.mem, 1) != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: SetParam per-frame failed"); goto fail; }
    { int e1 = (int)H264DECCheckMemSegmentation(hw.mem, hw.mem_size); if (e1 != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: segmentation error %d size %u", e1, (unsigned)hw.mem_size); goto fail; } }
    if (H264DECOpen(hw.mem) != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw: Open failed"); goto fail; }
    if (H264DECBegin(hw.mem) != H264_ERROR_OK) { H264DECClose(hw.mem); goto fail; }
    hw.on = 1;
    hw.bt709 = vt->color_matrix_coeffs == 1 || (vt->color_matrix_coeffs != 6 && vt->height >= 720);
    return 0;
fail:
    free(hw.mem); free(hw.fb);
    memset(&hw, 0, sizeof hw);
    return -1;
}
static int hw_feed(const uint8_t *buf, uint32_t len, double ts)
{
    int a = (int)H264DECSetBitstream(hw.mem, (uint8_t *)buf, len, ts), b = 0;
    if (a == H264_ERROR_OK) b = (int)H264DECExecute(hw.mem, hw.fb);
    if (a != H264_ERROR_OK) { snprintf(dbg, sizeof dbg, "hw set=%d len=%u", a, (unsigned)len); return 1; }
    if (b != H264_ERROR_OK && !dbg[0]) snprintf(dbg, sizeof dbg, "hw exec=%d (tolerated)", b);
    return 0;
}

static int avcc_to_annexb(uint8_t *dst, size_t cap)
{
    const uint8_t *e = vt->extra;
    size_t pos = 6, out = 0;
    unsigned n, i, pass;
    if (!e || vt->extra_size < 7 || e[0] != 1) return -1;
    for (pass = 0; pass < 2; pass++) {
        n = pass == 0 ? (e[5] & 31) : (pos < vt->extra_size ? e[pos++] : 0);
        for (i = 0; i < n; i++) {
            size_t len;
            if (vt->extra_size - pos < 2) return -1;
            len = ((size_t)e[pos] << 8) | e[pos + 1]; pos += 2;
            if (!len || len > vt->extra_size - pos || out + 4 + len > cap) return -1;
            dst[out++] = 0; dst[out++] = 0; dst[out++] = 0; dst[out++] = 1;
            memcpy(dst + out, e + pos, len); out += len; pos += len;
        }
    }
    return (int)out;
}

static int sw_params(m264 *d)
{
    const uint8_t *e = vt->extra;
    size_t pos = 6;
    unsigned n, i, pass;
    if (!e || vt->extra_size < 7 || e[0] != 1) return -1;
    for (pass = 0; pass < 2; pass++) {
        n = pass == 0 ? (e[5] & 31) : (pos < vt->extra_size ? e[pos++] : 0);
        for (i = 0; i < n; i++) {
            size_t len;
            if (vt->extra_size - pos < 2) return -1;
            len = ((size_t)e[pos] << 8) | e[pos + 1]; pos += 2;
            if (!len || len > vt->extra_size - pos || m264_decode_nal(d, e + pos, len, &(m264_frame){0}) < 0) return -1;
            pos += len;
        }
    }
    return 0;
}

static void skip_pts(int64_t cts)
{
    size_t lo = 0, hi = vt->n;
    while (lo < hi) { size_t mid = lo + (hi - lo) / 2; if (pts[mid] < cts) lo = mid + 1; else hi = mid; }
    if (lo < vt->n && pts[lo] == cts) skipped[lo] = 1;
}
static int sw_frame(m264 *d, const m264_frame *f, size_t *rank)
{
    int matrix = 0, full = 0;
    int64_t t;
    while (*rank < vt->n && skipped[*rank]) (*rank)++;
    if (*rank >= vt->n) return 0;
    t = pts[(*rank)++];
    if (m264_get_color_info(d, &matrix, &full) < 0) return -1;
    if (matrix == M264_MATRIX_UNSPECIFIED) matrix = f->height >= 720 ? M264_MATRIX_BT709 : M264_MATRIX_BT601;
    return push_planar(f->plane[0], f->stride[0], f->plane[1], f->plane[2], 1, f->stride[1], f->width, f->height, matrix == M264_MATRIX_BT709, full, t);
}

static int video_main(int argc, void *argv)
{
    uint8_t *data = NULL, *annex = NULL, hdr[1024];
    uint32_t cap = 0, acap = 0;
    int hdr_len = avcc_to_annexb(hdr, sizeof hdr), failed = 0, use_hw;
    size_t i = first_sample, rank = first_rank, fed = 0;
    int hw_errs = 0;
    m264 *sw = NULL;
    vs_state vs = {0, 0};
    (void)argc; (void)argv;
    use_hw = hdr_len > 0 && hw_open() == 0;
    decoder_name = use_hw ? "hardware" : "software";
restart:
    if (!use_hw) {
        sw = m264_new();
        if (!sw || m264_set_flags(sw, 0) || sw_params(sw)) { failed = 1; goto done; }
        decoder_name = "software";
        memset(skipped, 0, vt->n);
        rank = first_rank;
    }
    for (; i < vt->n && !failed && !quit_threads; i++) {
        const mmp4_sample *s = &vt->s[i];
        size_t pos = 0;
        if (s->size > VIDEO_SAMPLE_MAX) { failed = 1; break; }
        if (s->size > cap) { uint8_t *g = realloc(data, s->size); if (!g) { failed = 1; break; } data = g; cap = s->size; }
        if (!source_read(s->off, data, s->size)) { failed = 1; break; }
        if (use_hw) {
            size_t out = 0;
            uint32_t need = (uint32_t)(s->size + s->size / 2 + 64 + (size_t)hdr_len);
            if (need > acap) { uint8_t *g = realloc(annex, need); if (!g) { failed = 1; break; } annex = g; acap = need; }
            if (s->sync) { memcpy(annex, hdr, (size_t)hdr_len); out = (size_t)hdr_len; }
            while (pos < s->size) {
                size_t len = 0;
                int k;
                if (s->size - pos < (size_t)vt->nal_len) { failed = 1; break; }
                for (k = 0; k < vt->nal_len; k++) len = (len << 8) | data[pos++];
                if (!len || len > s->size - pos || out + 4 + len > acap) { failed = 1; break; }
                annex[out++] = 0; annex[out++] = 0; annex[out++] = 0; annex[out++] = 1;
                memcpy(annex + out, data + pos, len); out += len; pos += len;
            }
            if (failed) break;
            DCFlushRange(annex, (uint32_t)out);
            hw_errs = hw_feed(annex, (uint32_t)out, (double)s->cts) == 1;
            if (hw_errs || (++fed > 60 && hw.outs == 0)) {
                hw_close(); use_hw = 0;
                while (i > 0 && !vt->s[i].sync) i--;
                if (i < first_sample) i = first_sample;
                goto restart;
            }
        } else {
            int nonref = 0, idr = 0;
            int64_t lag = started && fq_n <= 1 ? 500000 : fq_n >= FQ * 3 / 4 ? -2000000 : 0;
            m264_frame f;
            if (!vs_classify(data, s->size, vt->nal_len, &nonref, &idr) && vs_decide(&vs, lag, nonref, idr)) { skip_pts(s->cts); continue; }
            m264_set_flags(sw, vs.lowq ? M264_FLAG_SKIP_LOOP_FILTER : 0);
            while (pos < s->size && !failed && !quit_threads) {
                size_t len = 0;
                int k, r;
                if (s->size - pos < (size_t)vt->nal_len) { failed = 1; break; }
                for (k = 0; k < vt->nal_len; k++) len = (len << 8) | data[pos++];
                if (!len || len > s->size - pos) { failed = 1; break; }
                r = m264_decode_nal(sw, data + pos, len, &f);
                pos += len;
                if (r < 0) { failed = 1; break; }
                while (r == M264_FRAME && !quit_threads) {
                    if (sw_frame(sw, &f, &rank)) { failed = !quit_threads; break; }
                    r = m264_next_frame(sw, &f);
                }
            }
        }
    }
    if (!failed && !quit_threads) {
        if (use_hw) { H264DECFlush(hw.mem); }
        else { m264_frame f; while (m264_flush(sw, &f) == M264_FRAME) if (sw_frame(sw, &f, &rank)) break; }
    }
done:
    if (use_hw) hw_close();
    if (sw) m264_free(sw);
    free(data); free(annex);
    if (failed && !quit_threads) { play_error = dbg[0] ? dbg : "the video could not be decoded"; v_failed = 1; }
    v_done = 1;
    return 0;
}

static struct {
    maac *dec; AXVoice *v[2]; int16_t *ring[2];
    unsigned rate; size_t idx; uint64_t written, played; uint32_t last;
    int ok, ended, playing; int16_t pcm[MAAC_FRAME_SAMPLES * MAAC_MAX_CHANNELS], st[MAAC_FRAME_SAMPLES * 2]; uint8_t enc[AUDIO_SAMPLE_MAX];
} au;

static uint64_t audio_played_total(void) { return au.ok ? au.played : 0; }
static void audio_poll(void)
{
    AXVoiceOffsets o;
    if (!au.v[0]) return;
    AXGetVoiceOffsets(au.v[0], &o);
    au.played += (o.currentOffset + RING - au.last) % RING;
    au.last = o.currentOffset;
}
static int audio_fill(void)
{
    const mmp4_sample *s;
    const maac_info *info;
    int n, i;
    uint32_t pos;
    if (au.idx >= at->n) { au.ended = 1; return 0; }
    s = &at->s[au.idx++];
    if (s->size > AUDIO_SAMPLE_MAX || !source_read(s->off, au.enc, s->size)) { au.ended = 1; return 0; }
    n = maac_decode(au.dec, au.enc, s->size, au.pcm);
    if (n < 0) return 1;
    info = maac_get_info(au.dec);
    if (audio_mix_stereo(au.st, au.pcm, n, info->channels)) return 1;
    pos = (uint32_t)(au.written % RING);
    for (i = 0; i < n; i++) { au.ring[0][(pos + i) % RING] = au.st[2 * i]; au.ring[1][(pos + i) % RING] = au.st[2 * i + 1]; }
    DCFlushRange(au.ring[0], RING * 2); DCFlushRange(au.ring[1], RING * 2);
    au.written += (uint64_t)n;
    return 1;
}
static void audio_zero_ahead(void)
{
    uint32_t pos = (uint32_t)(au.written % RING), n = 2048, i;
    for (i = 0; i < n; i++) { au.ring[0][(pos + i) % RING] = 0; au.ring[1][(pos + i) % RING] = 0; }
    DCFlushRange(au.ring[0], RING * 2); DCFlushRange(au.ring[1], RING * 2);
}
static int audio_main(int argc, void *argv)
{
    (void)argc; (void)argv;
    while (!quit_threads) {
        audio_poll();
        while (!quit_threads && !au.ended && au.written - au.played < RING - 3 * MAAC_FRAME_SAMPLES - 2048 && au.written - au.played < RING / 2 + 2048)
            if (!audio_fill()) break;
        if (au.ended && !au.playing) audio_zero_ahead();
        OSSleepTicks(OSMillisecondsToTicks(8));
    }
    return 0;
}

static void voice_setup(int c)
{
    AXVoice *v = au.v[c];
    AXVoiceDeviceMixData mix[6];
    AXVoiceVeData ve = { 0x8000, 0 };
    AXVoiceOffsets o = { AX_VOICE_FORMAT_LPCM16, AX_VOICE_LOOP_ENABLED, 0, RING - 1, 0, au.ring[c] };
    AXVoiceSrc sr;
    memset(mix, 0, sizeof mix);
    memset(&sr, 0, sizeof sr);
    mix[c].bus[0].volume = 0x8000;
    sr.ratio = (uint32_t)((double)au.rate / (double)AXGetInputSamplesPerSec() * 65536.0);
    AXVoiceBegin(v);
    AXSetVoiceType(v, 0);
    AXSetVoiceVe(v, &ve);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, mix);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, mix);
    AXSetVoiceOffsets(v, &o);
    AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_LINEAR);
    AXSetVoiceSrc(v, &sr);
    AXSetVoiceState(v, AX_VOICE_STATE_STOPPED);
    AXVoiceEnd(v);
}
static void audio_state_set(int play)
{
    for (int c = 0; c < 2; c++) if (au.v[c]) { AXVoiceBegin(au.v[c]); AXSetVoiceState(au.v[c], play ? AX_VOICE_STATE_PLAYING : AX_VOICE_STATE_STOPPED); AXVoiceEnd(au.v[c]); }
    au.playing = play;
}
static int audio_start(double t)
{
    const maac_info *info;
    memset(&au, 0, sizeof au);
    if (!at || !at->timescale || !at->n) return 0;
    if (!AXIsInit()) AXInit();
    au.dec = maac_new();
    if (!au.dec || maac_set_asc(au.dec, at->extra, at->extra_size)) return -1;
    info = maac_get_info(au.dec);
    if (!info->sample_rate || !info->channels || info->channels > MAAC_MAX_CHANNELS) return -1;
    au.rate = (unsigned)info->sample_rate;
    while (au.idx + 1 < at->n && (double)(at->s[au.idx + 1].dts - at->s[0].dts) / at->timescale <= t) au.idx++;
    for (int c = 0; c < 2; c++) {
        au.ring[c] = memalign(0x40, RING * 2);
        if (!au.ring[c]) return -1;
        memset(au.ring[c], 0, RING * 2);
        DCFlushRange(au.ring[c], RING * 2);
        au.v[c] = AXAcquireVoice(25, NULL, NULL);
        if (!au.v[c]) return -1;
        voice_setup(c);
    }
    au.ok = 1;
    while (au.written < RING / 2 && !au.ended) if (!audio_fill()) break;
    return thr_start(&audio_thr, audio_main, STACK_AUDIO, 12) ? -1 : 1;
}
static void audio_stop(void)
{
    quit_threads = 1;
    thr_join(&audio_thr);
    for (int c = 0; c < 2; c++) {
        if (au.v[c]) { AXVoiceBegin(au.v[c]); AXSetVoiceState(au.v[c], AX_VOICE_STATE_STOPPED); AXVoiceEnd(au.v[c]); AXFreeVoice(au.v[c]); }
        free(au.ring[c]);
    }
    if (au.dec) maac_free(au.dec);
    memset(&au, 0, sizeof au);
}

static void run_stop(void)
{
    quit_threads = 1;
    thr_join(&video_thr);
    audio_stop();
    free(g_colmap); g_colmap = NULL; g_lay_src_w = g_lay_src_h = 0;
    fq_r = fq_w = fq_n = 0;
}
static int run_start(double t)
{
    size_t i, rank = 0, first = 0;
    from_ticks = pts[0] + (int64_t)(t * vt->timescale);
    for (i = 0; i < vt->n; i++) if (vt->s[i].sync && vt->s[i].cts <= from_ticks) first = i;
    while (rank < vt->n && pts[rank] < vt->s[first].cts) rank++;
    first_sample = first; first_rank = rank;
    memset(skipped, 0, vt->n);
    quit_threads = 0; v_done = 0; v_failed = 0; started = 0; base_time = t;
    fq_r = fq_w = fq_n = 0;
    if (audio_start(t) < 0) { audio_stop(); quit_threads = 0; }
    return thr_start(&video_thr, video_main, STACK_VIDEO, 14);
}

static int compare_i64(const void *a, const void *b) { int64_t x = *(const int64_t *)a, y = *(const int64_t *)b; return x < y ? -1 : x > y; }

static uint8_t *load_index(uint32_t *length)
{
    uint64_t off = 0, size = src.size ? src.size : UINT64_MAX >> 1;
    uint8_t h[16];
    for (int boxes = 0; boxes < 64 && off + 8 <= size; boxes++) {
        uint64_t len, head = 8;
        if (!source_read(off, h, 8)) return NULL;
        len = (uint64_t)h[0] << 24 | h[1] << 16 | h[2] << 8 | h[3];
        if (len == 1) {
            if (!source_read(off + 8, h + 8, 8)) return NULL;
            for (len = 0, head = 8; head < 16; head++) len = len << 8 | h[head];
            head = 16;
        } else if (!len) len = size - off;
        if (len < head || len > size - off) break;
        if (!memcmp(h + 4, "moof", 4)) { play_error = "fragmented MP4 is not supported"; return NULL; }
        if (!memcmp(h + 4, "moov", 4)) {
            uint8_t *m = len <= (12u << 20) ? malloc((size_t)len) : NULL;
            if (m && !source_read(off, m, (uint32_t)len)) { free(m); m = NULL; }
            *length = (uint32_t)len;
            return m;
        }
        off += len;
    }
    play_error = "this is not an MP4 film";
    return NULL;
}

int wiiu_player_open(const wiiu_source *s, int out_w, int out_h, int allow_hardware)
{
    const char *error = NULL;
    uint32_t mlen = 0;
    wiiu_player_close();
    play_error = ""; decoder_name = "";
    src = *s; cw = out_w; ch = out_h; allow_hw = allow_hardware;
    OSInitMutex(&src_mu); OSInitMutex(&q_mu);
    running = 1; paused = 0; duration = 0;
    for (int i = 0; i < FQ; i++) { fq[i].px = calloc((size_t)cw * ch, 4); if (!fq[i].px) goto fail; }
    shown = calloc((size_t)cw * ch, 4);
    if (!shown) goto fail;
    moov = load_index(&mlen);
    if (!moov) goto fail;
    if (mmp4_open_index(&file, moov, mlen, src.size ? src.size : UINT64_MAX >> 1, &error)) { play_error = "the MP4 index is damaged"; goto fail; }
    vt = mmp4_find(&file, 1);
    at = mmp4_find(&file, 2);
    if (!vt || !vt->n || !vt->timescale || !vt->nal_len) { play_error = "no H.264 picture track"; goto fail; }
    pts = malloc(vt->n * sizeof *pts);
    skipped = calloc(vt->n, 1);
    if (!pts || !skipped) goto fail;
    for (size_t i = 0; i < vt->n; i++) pts[i] = vt->s[i].cts;
    qsort(pts, vt->n, sizeof *pts, compare_i64);
    duration = seconds_of(pts[vt->n - 1]) + 0.04;
    if (run_start(0)) goto fail;
    return 0;
fail:
    if (!play_error[0]) play_error = "not enough memory";
    wiiu_player_close();
    return -1;
}

void wiiu_player_close(void)
{
    if (!running) return;
    run_stop();
    mmp4_close(&file);
    memset(&file, 0, sizeof file);
    for (int i = 0; i < FQ; i++) { free(fq[i].px); fq[i].px = NULL; }
    free(shown); free(moov); free(pts); free(skipped);
    shown = NULL; moov = NULL; pts = NULL; skipped = NULL;
    running = 0;
}

void wiiu_player_pause(int p)
{
    if (!running || paused == !!p) return;
    paused = !!p;
    if (au.ok && started) audio_state_set(!paused);
    if (paused) paused_at = OSGetSystemTime(); else clock_since += OSGetSystemTime() - paused_at;
}

void wiiu_player_seek(double t)
{
    int was_paused = paused;
    if (!running) return;
    if (t > duration - 0.5) t = duration - 0.5;
    if (t < 0) t = 0;
    run_stop();
    paused = 0;
    if (run_start(t)) { running = 0; return; }
    if (was_paused) { paused = 1; paused_at = OSGetSystemTime(); }
}

int wiiu_player_step(const uint32_t **out)
{
    double t;
    int got = 0;
    if (!running) return WIIU_PLAY_FAILED;
    if (!started) {
        OSLockMutex(&q_mu);
        int ready = fq_n >= 3 || (v_done && fq_n);
        OSUnlockMutex(&q_mu);
        if (!ready) return v_done && !fq_n ? (v_failed ? WIIU_PLAY_FAILED : WIIU_PLAY_ENDED) : WIIU_PLAY_IDLE;
        started = 1;
        clock_since = OSGetSystemTime();
        if (paused) paused_at = clock_since;
        else if (au.ok) audio_state_set(1);
    }
    if (paused) return WIIU_PLAY_IDLE;
    t = wiiu_player_time();
    OSLockMutex(&q_mu);
    while (fq_n && fq[fq_r].px && fq[fq_r].pts <= t) {
        uint32_t *tmp = shown;
        shown = fq[fq_r].px;
        fq[fq_r].px = tmp;
        fq_r = (fq_r + 1) % FQ;
        fq_n--;
        got = 1;
    }
    OSUnlockMutex(&q_mu);
    if (got) { *out = shown; return WIIU_PLAY_DREW; }
    if (v_done && !fq_n) return v_failed ? WIIU_PLAY_FAILED : (t >= duration - 0.2 ? WIIU_PLAY_ENDED : WIIU_PLAY_IDLE);
    return WIIU_PLAY_IDLE;
}
