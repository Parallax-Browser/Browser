#include <gccore.h>
#include <asndlib.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/conf.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "m264.h"
#include "maac.h"
#include "mmp4.h"
#include "yuv.h"
#include "audio_mix.h"
#include "vsync.h"
#include "player.h"

#define printf(...) SYS_Report(__VA_ARGS__)
#define debug_add(metric, value) ((void)sizeof(value))

#define AUDIO_FRAMES_PER_BUFFER 8
#define AUDIO_FRAME_CAPACITY (MAAC_FRAME_SAMPLES * AUDIO_FRAMES_PER_BUFFER)
#define AUDIO_SAMPLES (AUDIO_FRAME_CAPACITY * 2)
#define AUDIO_BYTES (AUDIO_SAMPLES * sizeof(int16_t))
#define AUDIO_SAMPLE_MAX 8192
#define VIDEO_SAMPLE_MAX (1u << 20)
#define VIDEO_QUEUE_CAPACITY 64
#define VIDEO_QUEUE_BUFFER_US 1000000
#define VIDEO_QUEUE_MAX_BYTES (8u * 1024u * 1024u)
#define VIDEO_LATE_FRAME_US 100000
#define OVERLAY_MAX (640 * 64)

typedef struct {
    uint8_t encoded[AUDIO_SAMPLE_MAX];
    const mmp4_track *track;
    maac *decoder;
    unsigned sample_rate;
    size_t sample_index;
    int next_buffer, pending_buffer;
    lwp_t thread;
    volatile int active, need_data, stop_thread;
    int thread_started, pending, ended;
    uint64_t eof_time;
    uint64_t submitted;
} audio_state;

typedef struct {
    m264_frame frame;
    uint8_t *tex[3];
    unsigned tex_w[3], tex_h[3];
    uint8_t *storage;
    size_t bytes, allocated;
    int64_t pts;
    int bt709, full_range;
} video_frame_slot;

typedef struct {
    video_frame_slot slots[VIDEO_QUEUE_CAPACITY];
    size_t read_index, write_index, count, bytes;
    size_t capacity;
    mutex_t mutex;
    int mutex_ready, done, failed;
    volatile int stop, playing;
} video_queue;

typedef struct {
    uint8_t *data;
    uint32_t cap;
    size_t first;
    size_t pts_first;
    int64_t from;
    const mmp4_track *track;
    const int64_t *pts;
    size_t pts_count;
    uint8_t *skipped;
    m264 *decoder;
} video_decode_job;

static GXRModeObj *video_mode;
static float output_aspect;
static uint8_t *framebuffers[2];
static unsigned front_buffer;
static int gx_tev_mode = -1;
static void *gx_fifo;
static audio_state audio;
static video_queue video_frames;
#define AUDIO_BUFFERS 3
static int16_t audio_buffers[AUDIO_BUFFERS][AUDIO_SAMPLES] __attribute__((aligned(32)));
static int16_t decoded_audio[MAAC_FRAME_SAMPLES * MAAC_MAX_CHANNELS];
static uint16_t overlay_tex[OVERLAY_MAX] __attribute__((aligned(32)));
#define CURSOR_MAX 1024
static uint16_t cursor_tex[CURSOR_MAX] __attribute__((aligned(32)));

static const wii_source *source;
static wii_source source_copy;
static mutex_t source_mutex;
static const char *play_error = "";
static volatile int started, paused;
static double duration, base_time;
static volatile uint64_t clock_since, paused_at;
static mmp4 file;
static uint8_t *moov;
static const mmp4_track *video_track, *audio_track;
static int64_t *pts;
static uint8_t *skipped;
static video_decode_job job;
static lwp_t video_thread;
static int running, video_thread_started, queue_initialized;
static video_frame_slot shown;
static video_frame_slot waiting;
static int have_shown, have_waiting;
static int ended;

const char *wii_player_error(void) { return play_error; }

static int source_read(uint64_t off, void *dst, uint32_t len)
{
    int ok;
    LWP_MutexLock(source_mutex);
    ok = source->read(source->ctx, off, dst, len);
    LWP_MutexUnlock(source_mutex);
    return ok;
}

static void audio_callback(s32 voice)
{
    (void)voice;
    audio.need_data = 1;
}

static int audio_decode_buffer(int16_t *dst)
{
    size_t decoded_samples = 0;
    memset(dst, 0, AUDIO_BYTES);
    while (audio.sample_index < audio.track->n && decoded_samples < AUDIO_FRAME_CAPACITY) {
        const mmp4_sample *sample = &audio.track->s[audio.sample_index++];
        const maac_info *info;
        int samples;
        if (sample->size > AUDIO_SAMPLE_MAX || !source_read(sample->off, audio.encoded, sample->size))
            return -1;
        samples = maac_decode(audio.decoder, audio.encoded, sample->size, decoded_audio);
        if (samples < 0)
            return samples;
        if ((size_t)samples > AUDIO_FRAME_CAPACITY - decoded_samples)
            return -1;
        info = maac_get_info(audio.decoder);
        if (audio_mix_stereo(dst + 2 * decoded_samples, decoded_audio, samples, info->channels))
            return -1;
        decoded_samples += samples;
    }
    return (int)decoded_samples;
}

static void audio_restart(int buffer)
{
    if (ASND_SetVoice(0, VOICE_STEREO_16BIT, audio.sample_rate, 0, audio_buffers[buffer], AUDIO_BYTES, 255, 255,
                      audio_callback) != SND_OK)
        return;
    clock_since = gettime() - millisecs_to_ticks(audio.submitted * 1000 / audio.sample_rate);
    audio.next_buffer = (buffer + 1) % AUDIO_BUFFERS;
    audio.pending = 0;
    audio.need_data = 1;
}

static void audio_pump(void)
{
    int samples, buffer;
    if (!audio.active || paused)
        return;
    if (audio.ended) {
        uint64_t buffer_us = (uint64_t)AUDIO_FRAME_CAPACITY * 1000000 / audio.sample_rate;
        if (ticks_to_microsecs(gettime() - audio.eof_time) > buffer_us + 50000) {
            ASND_StopVoice(0);
            audio.active = 0;
        }
        return;
    }
    if (!audio.need_data)
        return;
    audio.need_data = 0;
    if (ASND_StatusVoice(0) != SND_UNUSED && ASND_TestVoiceBufferReady(0) != 1)
        return;
    if (audio.pending) {
        if (ASND_StatusVoice(0) == SND_UNUSED) {
            audio_restart(audio.pending_buffer);
            audio.submitted += AUDIO_FRAME_CAPACITY;
        } else if (ASND_AddVoice(0, audio_buffers[audio.pending_buffer], AUDIO_BYTES) == SND_OK) {
            audio.next_buffer = (audio.pending_buffer + 1) % AUDIO_BUFFERS;
            audio.pending = 0;
            audio.submitted += AUDIO_FRAME_CAPACITY;
        } else {
            audio.need_data = 1;
        }
        return;
    }
    buffer = audio.next_buffer;
    samples = audio_decode_buffer(audio_buffers[buffer]);
    if (samples <= 0) {
        audio.ended = 1;
        audio.eof_time = gettime();
        return;
    }
    DCFlushRange(audio_buffers[buffer], AUDIO_BYTES);
    if (ASND_StatusVoice(0) == SND_UNUSED) {
        audio_restart(buffer);
        audio.submitted += AUDIO_FRAME_CAPACITY;
    } else if (ASND_AddVoice(0, audio_buffers[buffer], AUDIO_BYTES) == SND_OK) {
        audio.next_buffer = (buffer + 1) % AUDIO_BUFFERS;
        audio.submitted += AUDIO_FRAME_CAPACITY;
    } else {
        audio.pending_buffer = buffer;
        audio.pending = 1;
        audio.need_data = 1;
    }
}

static void *audio_worker(void *arg)
{
    (void)arg;
    while (!audio.stop_thread) {
        audio_pump();
        usleep(1000);
    }
    return NULL;
}

static int audio_prepare(double t)
{
    const maac_info *info;
    int first, second;
    memset(&audio, 0, sizeof audio);
    if (!audio_track || !audio_track->timescale)
        return 0;
    audio.track = audio_track;
    audio.decoder = maac_new();
    if (!audio.decoder || maac_set_asc(audio.decoder, audio_track->extra, audio_track->extra_size))
        return -1;
    info = maac_get_info(audio.decoder);
    if (!info->sample_rate || !info->channels || info->channels > MAAC_MAX_CHANNELS)
        return -1;
    audio.sample_rate = info->sample_rate;
    while (audio.sample_index + 1 < audio_track->n &&
           (double)(audio_track->s[audio.sample_index + 1].dts - audio_track->s[0].dts) / audio_track->timescale <= t)
        audio.sample_index++;
    first = audio_decode_buffer(audio_buffers[0]);
    if (first <= 0)
        return -1;
    second = audio_decode_buffer(audio_buffers[1]);
    if (second < 0)
        return -1;
    DCFlushRange(audio_buffers, sizeof audio_buffers);
    audio.submitted = AUDIO_FRAME_CAPACITY;
    audio.ended = !second;
    audio.next_buffer = 2;
    return 1;
}

static void audio_go(void)
{
    if (!audio.decoder)
        return;
    if (ASND_SetVoice(0, VOICE_STEREO_16BIT, audio.sample_rate, 0, audio_buffers[0], AUDIO_BYTES, 255, 255,
                      audio_callback) != SND_OK)
        return;
    audio.active = 1;
    if (audio.ended)
        audio.eof_time = gettime();
    else if (ASND_AddVoice(0, audio_buffers[1], AUDIO_BYTES) == SND_OK)
        audio.submitted += AUDIO_FRAME_CAPACITY;
    else {
        audio.pending_buffer = 1;
        audio.pending = 1;
        audio.need_data = 1;
    }
    if (LWP_CreateThread(&audio.thread, audio_worker, NULL, NULL, 128 * 1024, 80) >= 0)
        audio.thread_started = 1;
}

static void audio_stop(void)
{
    if (audio.thread_started) {
        audio.stop_thread = 1;
        LWP_JoinThread(audio.thread, NULL);
    }
    ASND_StopVoice(0);
    if (audio.decoder)
        maac_free(audio.decoder);
    memset(&audio, 0, sizeof audio);
}

static int parse_avcc(m264 *decoder, const mmp4_track *track)
{
    const uint8_t *extra = track->extra;
    size_t pos = 6;
    unsigned sps_count, pps_count, i;
    if (!extra || track->extra_size < 7 || extra[0] != 1)
        return -1;
    sps_count = extra[5] & 31;
    for (i = 0; i < sps_count; i++) {
        size_t length;
        int result;
        if (track->extra_size - pos < 2)
            return -1;
        length = ((size_t)extra[pos] << 8) | extra[pos + 1];
        pos += 2;
        if (!length || length > track->extra_size - pos)
            return -1;
        result = m264_decode_nal(decoder, extra + pos, length, &(m264_frame){0});
        if (result < 0)
            return -1;
        pos += length;
    }
    if (pos >= track->extra_size)
        return -1;
    pps_count = extra[pos++];
    for (i = 0; i < pps_count; i++) {
        size_t length;
        int result;
        if (track->extra_size - pos < 2)
            return -1;
        length = ((size_t)extra[pos] << 8) | extra[pos + 1];
        pos += 2;
        if (!length || length > track->extra_size - pos)
            return -1;
        result = m264_decode_nal(decoder, extra + pos, length, &(m264_frame){0});
        if (result < 0)
            return -1;
        pos += length;
    }
    return 0;
}

static int compare_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a;
    int64_t y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

static void gx_yuv_stage(u8 stage, u8 coord, u8 map, u8 ksel, u8 d, u8 op, u8 clamp)
{
    GX_SetTevDirect(stage);
    GX_SetTevSwapMode(stage, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GX_SetTevOrder(stage, coord, map, GX_COLORNULL);
    GX_SetTevKColorSel(stage, ksel);
    GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, d);
    GX_SetTevColorOp(stage, op, GX_TB_ZERO, GX_CS_SCALE_1, clamp, GX_TEVPREV);
    GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
    GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void gx_setup_yuv_tev(int bt709, int full_range)
{
    yuv_tev_params p;
    GXColorS10 offsets;
    u8 stage = 0;
    yuv_tev_setup(&p, bt709, full_range);
    offsets.r = p.off[0];
    offsets.g = p.off[1];
    offsets.b = p.off[2];
    offsets.a = 255;
    GX_SetTevColorS10(GX_TEVREG0, offsets);
    GX_SetTevKColor(GX_KCOLOR0, (GXColor){0, 0, p.kb, p.ky});
    GX_SetTevKColor(GX_KCOLOR1, (GXColor){p.kr, 0, 0, 0});
    GX_SetTevKColor(GX_KCOLOR2, (GXColor){0, p.kgv, 0, 0});
    GX_SetTevKColor(GX_KCOLOR3, (GXColor){0, p.kgu, 0, 0});
    gx_yuv_stage(stage++, GX_TEXCOORD0, GX_TEXMAP0, GX_TEV_KCSEL_1, GX_CC_C0, GX_TEV_ADD, GX_FALSE);
    if (p.ky)
        gx_yuv_stage(stage++, GX_TEXCOORD0, GX_TEXMAP0, GX_TEV_KCSEL_K0_A, GX_CC_CPREV, GX_TEV_ADD, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP2, GX_TEV_KCSEL_K1, GX_CC_CPREV, GX_TEV_ADD, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP2, GX_TEV_KCSEL_K1, GX_CC_CPREV, GX_TEV_ADD, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP2, GX_TEV_KCSEL_K2, GX_CC_CPREV, GX_TEV_SUB, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP1, GX_TEV_KCSEL_K3, GX_CC_CPREV, GX_TEV_SUB, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP1, GX_TEV_KCSEL_K0, GX_CC_CPREV, GX_TEV_ADD, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP1, GX_TEV_KCSEL_K0, GX_CC_CPREV, GX_TEV_ADD, GX_FALSE);
    gx_yuv_stage(stage++, GX_TEXCOORD1, GX_TEXMAP1, GX_TEV_KCSEL_K0, GX_CC_CPREV, GX_TEV_ADD, GX_TRUE);
    GX_SetNumTevStages(stage);
}

static void gx_load_i8(GXTexObj *obj, const video_frame_slot *slot, int plane, u8 map)
{
    GX_InitTexObj(obj, slot->tex[plane], (u16)slot->tex_w[plane], (u16)slot->tex_h[plane],
                  GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjFilterMode(obj, GX_LINEAR, GX_LINEAR);
    GX_LoadTexObj(obj, map);
}

static int video_queue_init(void)
{
    memset(&video_frames, 0, sizeof video_frames);
    if (LWP_MutexInit(&video_frames.mutex, false) < 0)
        return -1;
    video_frames.mutex_ready = 1;
    return 0;
}

static int video_queue_push(const m264_frame *frame, int64_t pts,
                            int matrix, int full_range)
{
    size_t width, height, chroma_width, chroma_height;
    size_t y_bytes, chroma_bytes, bytes;
    uint8_t *storage, *u, *v;
    uint64_t tile_start;
    video_frame_slot *slot;
    uint64_t queue_wait_ticks = 0;
    if (frame->width <= 0 || frame->height <= 0)
        return -1;
    width = (size_t)frame->width;
    height = (size_t)frame->height;
    chroma_width = (width + 1) / 2;
    chroma_height = (height + 1) / 2;
    if (width > 1024 || height > 1024)
        return -1;
    y_bytes = yuv_i8_size((unsigned)width, (unsigned)height);
    chroma_bytes = yuv_i8_size((unsigned)chroma_width, (unsigned)chroma_height);
    if (chroma_bytes > ((size_t)-1 - y_bytes) / 2)
        return -1;
    bytes = y_bytes + chroma_bytes * 2;
    if (bytes > VIDEO_QUEUE_MAX_BYTES ||
        frame->stride[0] < frame->width ||
        frame->stride[1] < (int)chroma_width ||
        frame->stride[2] < (int)chroma_width)
        return -1;
    if (!video_frames.capacity) {
        size_t fit = VIDEO_QUEUE_MAX_BYTES / bytes + 4;
        video_frames.capacity = fit < VIDEO_QUEUE_CAPACITY ? fit : VIDEO_QUEUE_CAPACITY;
    }
    for (;;) {
        if (LWP_MutexLock(video_frames.mutex) < 0)
            return -1;
        if (video_frames.stop) {
            LWP_MutexUnlock(video_frames.mutex);
            return -1;
        }
        if (video_frames.count + 4 < video_frames.capacity &&
            bytes <= VIDEO_QUEUE_MAX_BYTES - video_frames.bytes) {
            video_frames.bytes += bytes;
            LWP_MutexUnlock(video_frames.mutex);
            break;
        }
        LWP_MutexUnlock(video_frames.mutex);
        {
            uint64_t wait_start = gettime();
            usleep(1000);
            queue_wait_ticks += gettime() - wait_start;
        }
    }
    if (queue_wait_ticks) {
        debug_add(DEBUG_QUEUE_WAIT_TICKS, queue_wait_ticks);
        debug_add(DEBUG_QUEUE_WAITS, 1);
    }
    slot = &video_frames.slots[video_frames.write_index];
    storage = slot->storage;
    if (!storage || slot->allocated != bytes) {
        storage = (uint8_t *)memalign(32, bytes);
        if (!storage) {
            LWP_MutexLock(video_frames.mutex);
            video_frames.bytes -= bytes;
            LWP_MutexUnlock(video_frames.mutex);
            return -1;
        }
        free(slot->storage);
        slot->storage = storage;
        slot->allocated = bytes;
    }
    u = storage + y_bytes;
    v = u + chroma_bytes;
    tile_start = gettime();
    yuv_plane_to_i8(storage, frame->plane[0], frame->stride[0],
                    (unsigned)width, (unsigned)height);
    yuv_plane_to_i8(u, frame->plane[1], frame->stride[1],
                    (unsigned)chroma_width, (unsigned)chroma_height);
    yuv_plane_to_i8(v, frame->plane[2], frame->stride[2],
                    (unsigned)chroma_width, (unsigned)chroma_height);
    DCFlushRange(storage, (u32)bytes);
    debug_add(DEBUG_CONVERT_TICKS, gettime() - tile_start);
    debug_add(DEBUG_CONVERT_FRAMES, 1);
    if (LWP_MutexLock(video_frames.mutex) < 0) {
        free(storage);
        return -1;
    }
    if (video_frames.stop) {
        video_frames.bytes -= bytes;
        LWP_MutexUnlock(video_frames.mutex);
        free(storage);
        return -1;
    }
    slot->storage = storage;
    slot->bytes = bytes;
    slot->pts = pts;
    slot->bt709 = matrix == M264_MATRIX_BT709 ||
                  (matrix == M264_MATRIX_UNSPECIFIED && height >= 720);
    slot->full_range = full_range;
    slot->frame.width = frame->width;
    slot->frame.height = frame->height;
    slot->frame.plane[0] = storage;
    slot->frame.plane[1] = u;
    slot->frame.plane[2] = v;
    slot->tex[0] = storage;
    slot->tex[1] = u;
    slot->tex[2] = v;
    slot->tex_w[0] = yuv_i8_width((unsigned)width);
    slot->tex_h[0] = yuv_i8_height((unsigned)height);
    slot->tex_w[1] = slot->tex_w[2] = yuv_i8_width((unsigned)chroma_width);
    slot->tex_h[1] = slot->tex_h[2] = yuv_i8_height((unsigned)chroma_height);
    slot->frame.stride[0] = (int)slot->tex_w[0];
    slot->frame.stride[1] = (int)slot->tex_w[1];
    slot->frame.stride[2] = (int)slot->tex_w[2];
    video_frames.write_index = (video_frames.write_index + 1) % video_frames.capacity;
    video_frames.count++;
    LWP_MutexUnlock(video_frames.mutex);
    return 0;
}

static int video_queue_pop(video_frame_slot *slot)
{
    if (LWP_MutexLock(video_frames.mutex) < 0)
        return -1;
    if (!video_frames.count) {
        LWP_MutexUnlock(video_frames.mutex);
        return 0;
    }
    *slot = video_frames.slots[video_frames.read_index];
    video_frames.read_index = (video_frames.read_index + 1) % video_frames.capacity;
    video_frames.count--;
    LWP_MutexUnlock(video_frames.mutex);
    return 1;
}

static void video_queue_release(video_frame_slot *slot)
{
    if (LWP_MutexLock(video_frames.mutex) == 0) {
        video_frames.bytes -= slot->bytes;
        LWP_MutexUnlock(video_frames.mutex);
    }
    slot->frame = (m264_frame){0};
    slot->pts = 0;
    slot->bytes = 0;
    slot->bt709 = 0;
    slot->full_range = 0;
}

static void video_queue_finish(int failed)
{
    if (LWP_MutexLock(video_frames.mutex) == 0) {
        video_frames.failed = failed;
        video_frames.done = 1;
        LWP_MutexUnlock(video_frames.mutex);
    }
}

static int video_queue_ready(unsigned timescale)
{
    int ready = 0;
    if (LWP_MutexLock(video_frames.mutex) < 0)
        return -1;
    if (video_frames.count) {
        video_frame_slot *first = &video_frames.slots[video_frames.read_index];
        size_t last_index = (video_frames.write_index + video_frames.capacity - 1) %
                            video_frames.capacity;
        video_frame_slot *last = &video_frames.slots[last_index];
        uint64_t duration = 0;
        if (last->pts >= first->pts && timescale) {
            uint64_t ticks = (uint64_t)last->pts - (uint64_t)first->pts;
            duration = (ticks / timescale) * 1000000 +
                       (ticks % timescale) * 1000000 / timescale;
        }
        ready = video_frames.done ||
                video_frames.count + 4 >= video_frames.capacity ||
                video_frames.bytes >= VIDEO_QUEUE_MAX_BYTES ||
                video_frames.bytes >= VIDEO_QUEUE_MAX_BYTES - last->bytes ||
                duration >= VIDEO_QUEUE_BUFFER_US;
    } else {
        ready = video_frames.done;
    }
    LWP_MutexUnlock(video_frames.mutex);
    return ready;
}

static int video_queue_status(size_t *count, int *done, int *failed)
{
    if (LWP_MutexLock(video_frames.mutex) < 0)
        return -1;
    *count = video_frames.count;
    *done = video_frames.done;
    *failed = video_frames.failed;
    LWP_MutexUnlock(video_frames.mutex);
    return 0;
}

static void video_queue_stop(void)
{
    if (LWP_MutexLock(video_frames.mutex) == 0) {
        video_frames.stop = 1;
        LWP_MutexUnlock(video_frames.mutex);
    }
}

static void video_queue_destroy(void)
{
    size_t i;
    for (i = 0; i < VIDEO_QUEUE_CAPACITY; i++)
        free(video_frames.slots[i].storage);
    if (video_frames.mutex_ready)
        LWP_MutexDestroy(video_frames.mutex);
    memset(&video_frames, 0, sizeof video_frames);
}

static int video_decode_frame(video_decode_job *j, const m264_frame *frame, size_t *pts_index)
{
    int matrix, full_range;
    int64_t at;
    while (*pts_index < j->pts_count && j->skipped[*pts_index])
        (*pts_index)++;
    if (*pts_index >= j->pts_count)
        return 0;
    at = j->pts[(*pts_index)++];
    if (at < j->from)
        return video_frames.stop ? -1 : 0;
    if (m264_get_color_info(j->decoder, &matrix, &full_range) < 0)
        return -1;
    return video_queue_push(frame, at, matrix, full_range);
}

static int64_t video_worker_lag_us(void)
{
    size_t count = 0, bytes = 0, capacity = VIDEO_QUEUE_CAPACITY;
    if (!video_frames.playing)
        return 0;
    if (LWP_MutexLock(video_frames.mutex) == 0) {
        count = video_frames.count;
        bytes = video_frames.bytes;
        LWP_MutexUnlock(video_frames.mutex);
    }
    if (count && bytes >= count) {
        size_t by_bytes = VIDEO_QUEUE_MAX_BYTES / (bytes / count);
        if (by_bytes < capacity)
            capacity = by_bytes ? by_bytes : 1;
    }
    if (count >= capacity * 3 / 4)
        return -2000000;
    if (count >= capacity / 2)
        return -500000;
    if (count <= capacity / 4)
        return 500000;
    return 0;
}

static void video_skip_pts(video_decode_job *job, int64_t cts)
{
    size_t lo = 0, hi = job->pts_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (job->pts[mid] < cts)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < job->pts_count && job->pts[lo] == cts)
        job->skipped[lo] = 1;
}

static void *video_decode_worker(void *arg)
{
    video_decode_job *j = (video_decode_job *)arg;
    size_t i, pts_index = j->pts_first;
    int failed = 0;
    vs_state sync_state = {0, 0};
    m264_frame frame;
    for (i = j->first; i < j->track->n && !failed && !video_frames.stop; i++) {
        const mmp4_sample *sample = &j->track->s[i];
        size_t pos = 0, end = sample->size;
        int nonref = 0, idr = 0;
        int64_t lag_us = video_worker_lag_us();
        if (sample->size > VIDEO_SAMPLE_MAX) {
            failed = 1;
            break;
        }
        if (sample->size > j->cap) {
            uint8_t *grown = (uint8_t *)realloc(j->data, sample->size);
            if (!grown) {
                failed = 1;
                break;
            }
            j->data = grown;
            j->cap = sample->size;
        }
        if (!source_read(sample->off, j->data, sample->size)) {
            failed = 1;
            break;
        }
        if (!vs_classify(j->data, sample->size, j->track->nal_len, &nonref, &idr) &&
            vs_decide(&sync_state, lag_us, nonref, idr)) {
            video_skip_pts(j, sample->cts);
            continue;
        }
        m264_set_flags(j->decoder, sync_state.lowq ? M264_FLAG_SKIP_LOOP_FILTER : 0);
        while (pos < end && !failed && !video_frames.stop) {
            size_t length = 0;
            int k, decoded;
            if (end - pos < (size_t)j->track->nal_len) {
                failed = 1;
                break;
            }
            for (k = 0; k < j->track->nal_len; k++)
                length = (length << 8) | j->data[pos++];
            if (!length || length > end - pos) {
                failed = 1;
                break;
            }
            decoded = m264_decode_nal(j->decoder, j->data + pos, length, &frame);
            pos += length;
            if (decoded < 0) {
                failed = 1;
                break;
            }
            while (decoded == M264_FRAME && !video_frames.stop) {
                if (video_decode_frame(j, &frame, &pts_index)) {
                    failed = !video_frames.stop;
                    break;
                }
                decoded = m264_next_frame(j->decoder, &frame);
            }
        }
    }
    while (!failed && !video_frames.stop && m264_flush(j->decoder, &frame) == M264_FRAME)
        if (video_decode_frame(j, &frame, &pts_index))
            failed = !video_frames.stop;
    video_queue_finish(failed);
    return NULL;
}

static double seconds_of(int64_t tick)
{
    return (double)(tick - pts[0]) / video_track->timescale;
}

static void run_stop(void)
{
    if (video_thread_started) {
        video_queue_stop();
        LWP_JoinThread(video_thread, NULL);
        video_thread_started = 0;
    }
    audio_stop();
    if (have_waiting)
        video_queue_release(&waiting);
    have_waiting = 0;
    have_shown = 0;
    if (queue_initialized)
        video_queue_destroy();
    queue_initialized = 0;
    if (job.decoder)
        m264_free(job.decoder);
    job.decoder = NULL;
}

static int run_start(double t)
{
    size_t i, first = 0, rank = 0;
    int64_t from = pts[0] + (int64_t)(t * video_track->timescale);
    for (i = 0; i < video_track->n; i++)
        if (video_track->s[i].sync && video_track->s[i].cts <= from)
            first = i;
    while (rank < video_track->n && pts[rank] < video_track->s[first].cts)
        rank++;
    memset(skipped, 0, video_track->n);
    job.first = first;
    job.pts_first = rank;
    job.from = from;
    job.decoder = m264_new();
    if (!job.decoder || m264_set_flags(job.decoder, 0) || parse_avcc(job.decoder, video_track)) {
        play_error = "unsupported H.264";
        return -1;
    }
    if (video_queue_init())
        return -1;
    queue_initialized = 1;
    base_time = t;
    started = 0;
    ended = 0;
    if (audio_prepare(t) < 0)
        audio_stop();
    if (LWP_CreateThread(&video_thread, video_decode_worker, &job, NULL, 128 * 1024, 60) < 0)
        return -1;
    video_thread_started = 1;
    return 0;
}

double wii_player_time(void)
{
    double t = base_time;
    if (!running)
        return 0;
    if (started)
        t += ticks_to_millisecs((paused ? paused_at : gettime()) - clock_since) / 1000.0;
    return duration > 0 && t > duration ? duration : t;
}
double wii_player_duration(void) { return duration; }
int wii_player_paused(void) { return paused; }
int wii_player_buffering(void) { return running && !started; }

void wii_player_pause(int p)
{
    if (!running || paused == !!p)
        return;
    paused = !!p;
    if (audio.active)
        ASND_PauseVoice(0, paused);
    if (paused)
        paused_at = gettime();
    else
        clock_since += gettime() - paused_at;
}

void wii_player_seek(double t)
{
    int was_paused = paused;
    if (!running)
        return;
    if (t > duration - 0.5)
        t = duration - 0.5;
    if (t < 0)
        t = 0;
    run_stop();
    paused = 0;
    if (run_start(t)) {
        running = 0;
        return;
    }
    if (was_paused) {
        paused = 1;
        paused_at = gettime();
    }
}

static void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, float cu0, float cv1, float cu1)
{
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position3f32(x, y, 0);         GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(u0, v0); GX_TexCoord2f32(cu0, v0);
    GX_Position3f32(x + w, y, 0);     GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(u1, v0); GX_TexCoord2f32(cu1, v0);
    GX_Position3f32(x + w, y + h, 0); GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(u1, v1); GX_TexCoord2f32(cu1, cv1);
    GX_Position3f32(x, y + h, 0);     GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(u0, v1); GX_TexCoord2f32(cu0, cv1);
    GX_End();
}

static void draw_picture(const video_frame_slot *slot)
{
    const m264_frame *frame = &slot->frame;
    unsigned width = (unsigned)frame->width, height = (unsigned)frame->height;
    float screen_height = video_mode->efbHeight, logical_width = screen_height * output_aspect;
    float aspect = (float)width / height, draw_x = 0, draw_y = 0, draw_width = logical_width, draw_height = screen_height;
    float cu0;
    GXTexObj tex_y, tex_u, tex_v;
    int tev_mode = (slot->bt709 ? 1 : 0) | (slot->full_range ? 2 : 0);
    if (tev_mode != gx_tev_mode) {
        gx_setup_yuv_tev(slot->bt709, slot->full_range);
        gx_tev_mode = tev_mode;
    }
    GX_InvalidateTexAll();
    gx_load_i8(&tex_y, slot, 0, GX_TEXMAP0);
    gx_load_i8(&tex_u, slot, 1, GX_TEXMAP1);
    gx_load_i8(&tex_v, slot, 2, GX_TEXMAP2);
    if (aspect > output_aspect) {
        draw_height = logical_width / aspect;
        draw_y = (screen_height - draw_height) * 0.5f;
    } else {
        draw_width = screen_height * aspect;
        draw_x = (logical_width - draw_width) * 0.5f;
    }
    cu0 = 0.25f / slot->tex_w[1];
    quad(draw_x, draw_y, draw_width, draw_height, 0, 0, (float)width / slot->tex_w[0], (float)height / slot->tex_h[0], cu0,
         (float)((height + 1) / 2) / slot->tex_h[1], (float)((width + 1) / 2) / slot->tex_w[1] + cu0);
}

static void draw_overlay(const wii_overlay *o)
{
    float sx = video_mode->efbHeight * output_aspect / o->screen_w, sy = (float)video_mode->efbHeight / o->screen_h;
    gx_tev_mode = -1;
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTevStages(1);
    if (o->visible && o->w > 0 && o->h > 0 && (size_t)((o->w + 31) / 32) * (size_t)((o->h + 15) / 16) * 512 <= OVERLAY_MAX) {
        int x, y, px, py;
        for (py = 0; py < o->h; py += 16)
            for (px = 0; px < o->w; px += 32) {
                uint16_t *piece = overlay_tex + (size_t)(py / 16 * ((o->w + 31) / 32) + px / 32) * 512;
                int w = o->w - px < 32 ? o->w - px : 32, h = o->h - py < 16 ? o->h - py : 16;
                GXTexObj tex;
                for (y = 0; y < 16; y++)
                    for (x = 0; x < 32; x++) {
                        uint32_t p = o->pixels[(py + (y < h ? y : h - 1)) * o->w + px + (x < w ? x : w - 1)];
                        piece[((y >> 2) * 8 + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)] =
                            (uint16_t)(((p >> 8) & 0xf800) | ((p >> 5) & 0x07e0) | ((p >> 3) & 0x001f));
                    }
                DCFlushRange(piece, 1024);
                GX_InvalidateTexAll();
                GX_InitTexObj(&tex, piece, 32, 16, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
                GX_LoadTexObj(&tex, GX_TEXMAP0);
                GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
                GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
                quad((o->x + px) * sx, (o->y + py) * sy, w * sx, h * sy, 0, 0, w / 32.0f, h / 16.0f, 0, h / 16.0f, w / 32.0f);
            }
    }
    if (o->pointer_x >= 0 && o->cursor_alpha && o->cursor_w * o->cursor_h <= CURSOR_MAX) {
        GXTexObj tex;
        int x, y;
        for (y = 0; y < o->cursor_h; y++)
            for (x = 0; x < o->cursor_w; x++)
                cursor_tex[((y >> 2) * (o->cursor_w >> 2) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3)] =
                    (uint16_t)(o->cursor_alpha[y * o->cursor_w + x] << 8 | o->cursor_luma[y * o->cursor_w + x]);
        DCFlushRange(cursor_tex, (u32)o->cursor_w * o->cursor_h * 2);
        GX_InvalidateTexAll();
        GX_InitTexObj(&tex, cursor_tex, (u16)o->cursor_w, (u16)o->cursor_h, GX_TF_IA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_LoadTexObj(&tex, GX_TEXMAP0);
        GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
        GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        quad((o->pointer_x - 1) * sx, (o->pointer_y - 1) * sy, o->cursor_w * sx, o->cursor_h * sy, 0, 0, 1, 1, 0, 1, 1);
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    }
}

static void draw(const wii_overlay *o)
{
    unsigned back = front_buffer ^ 1;
    GX_SetViewport(1.0f / 24.0f, 1.0f / 24.0f, video_mode->fbWidth, video_mode->efbHeight, 0, 1);
    GX_SetScissor(0, 0, video_mode->fbWidth, video_mode->efbHeight);
    if (have_shown)
        draw_picture(&shown);
    draw_overlay(o);
    GX_CopyDisp(framebuffers[back], GX_TRUE);
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(framebuffers[back]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    front_buffer ^= 1;
}

int wii_player_step(const wii_overlay *o)
{
    int new_picture = 0, done = 0, failed = 0;
    size_t count = 0;
    if (!running) {
        return WII_PLAY_FAILED;
    }
    if (video_queue_status(&count, &done, &failed))
        return WII_PLAY_FAILED;
    if (!started && video_queue_ready(video_track->timescale) > 0 && count) {
        started = 1;
        video_frames.playing = 1;
        clock_since = paused_at = gettime();
        audio_go();
        if (audio.active && paused)
            ASND_PauseVoice(0, 1);
    }
    while (started && !(paused && have_shown)) {
        if (!have_waiting)
            have_waiting = video_queue_pop(&waiting) > 0;
        if (!have_waiting || (have_shown && seconds_of(waiting.pts) > wii_player_time()))
            break;
        if (have_shown)
            video_queue_release(&shown);
        shown = waiting;
        have_shown = 1;
        have_waiting = 0;
        new_picture = 1;
        if (wii_player_time() - seconds_of(shown.pts) <= VIDEO_LATE_FRAME_US / 1000000.0)
            break;
    }
    if (done && !count && !have_waiting && !audio.active) {
        if (failed) {
            play_error = "decoding stopped (unsupported H.264 or the connection broke)";
            return WII_PLAY_FAILED;
        }
        ended = 1;
        return WII_PLAY_ENDED;
    }
    if (new_picture || o->changed) {
        draw(o);
        return WII_PLAY_DREW;
    }
    return WII_PLAY_IDLE;
}

static uint8_t *load_index(uint32_t *length)
{
    uint64_t off = 0, size = source->size ? source->size : UINT64_MAX >> 1;
    uint8_t h[16];
    int boxes;
    for (boxes = 0; boxes < 64 && off + 8 <= size; boxes++) {
        uint64_t len, head = 8;
        if (!source_read(off, h, 8))
            return NULL;
        len = (uint64_t)h[0] << 24 | h[1] << 16 | h[2] << 8 | h[3];
        if (len == 1) {
            int i;
            if (!source_read(off + 8, h + 8, 8))
                return NULL;
            for (len = 0, i = 8; i < 16; i++)
                len = len << 8 | h[i];
            head = 16;
        } else if (!len) {
            len = size - off;
        }
        if (len < head || len > size - off)
            break;
        if (!memcmp(h + 4, "moof", 4)) {
            play_error = "fragmented MP4 is not supported";
            return NULL;
        }
        if (!memcmp(h + 4, "moov", 4)) {
            uint8_t *moov = len <= (12u << 20) ? (uint8_t *)malloc((size_t)len) : NULL;
            if (moov && !source_read(off, moov, (uint32_t)len)) {
                free(moov);
                moov = NULL;
            }
            *length = (uint32_t)len;
            return moov;
        }
        off += len;
    }
    play_error = "this is not an MP4 film";
    return NULL;
}

static int gx_start_video(GXRModeObj *mode, void *fb0, void *fb1)
{
    Mtx model;
    Mtx44 projection;
    float y_scale;
    unsigned xfb_height;
    video_mode = mode;
    framebuffers[0] = fb0;
    framebuffers[1] = fb1;
    front_buffer = 0;
    output_aspect = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 16.0f / 9.0f : 4.0f / 3.0f;
    if (!gx_fifo) {
        gx_fifo = memalign(32, 256 * 1024);
        if (!gx_fifo)
            return -1;
        memset(gx_fifo, 0, 256 * 1024);
        GX_Init(gx_fifo, 256 * 1024);
    }
    GX_SetCopyClear((GXColor){0, 0, 0, 255}, GX_MAX_Z24);
    GX_SetViewport(1.0f / 24.0f, 1.0f / 24.0f, video_mode->fbWidth, video_mode->efbHeight, 0, 1);
    y_scale = GX_GetYScaleFactor(video_mode->efbHeight, video_mode->xfbHeight);
    xfb_height = GX_SetDispCopyYScale(y_scale);
    GX_SetScissor(0, 0, video_mode->fbWidth, video_mode->efbHeight);
    GX_SetDispCopySrc(0, 0, video_mode->fbWidth, video_mode->efbHeight);
    GX_SetDispCopyDst(video_mode->fbWidth, xfb_height);
    {
        static u8 sharp[7] = {0, 0, 21, 22, 21, 0, 0};
        GX_SetCopyFilter(video_mode->aa, video_mode->sample_pattern, GX_TRUE, sharp);
    }
    GX_SetFieldMode(video_mode->field_rendering,
                    video_mode->viHeight == 2 * video_mode->xfbHeight ? GX_ENABLE : GX_DISABLE);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetPixelFmt(video_mode->aa ? GX_PF_RGB565_Z16 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_TRUE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_TRUE);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX1, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX1, GX_TEX_ST, GX_F32, 0);
    GX_SetNumChans(1);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX1, GX_IDENTITY);
    gx_setup_yuv_tev(0, 0);
    gx_tev_mode = 0;
    guMtxIdentity(model);
    guOrtho(projection, 0, video_mode->efbHeight, 0,
            video_mode->efbHeight * output_aspect, 0, 1);
    GX_LoadProjectionMtx(projection, GX_ORTHOGRAPHIC);
    GX_LoadPosMtxImm(model, GX_PNMTX0);
    GX_CopyDisp(framebuffers[1], GX_TRUE);
    GX_DrawDone();
    return 0;
}

int wii_player_open(const wii_source *src, GXRModeObj *mode, void *fb0, void *fb1)
{
    const char *error = NULL;
    uint32_t mlen = 0;
    size_t i;
    wii_player_close();
    play_error = "";
    source_copy = *src;
    source = &source_copy;
    if (LWP_MutexInit(&source_mutex, false) < 0)
        return -1;
    running = 1;
    paused = 0;
    duration = 0;
    moov = load_index(&mlen);
    if (!moov)
        goto fail;
    if (mmp4_open_index(&file, moov, mlen, src->size ? src->size : UINT64_MAX >> 1, &error)) {
        play_error = "the MP4 index is damaged";
        goto fail;
    }
    video_track = mmp4_find(&file, 1);
    audio_track = mmp4_find(&file, 2);
    if (!video_track || !video_track->n || !video_track->timescale || !video_track->nal_len) {
        play_error = "no H.264 picture track";
        goto fail;
    }
    pts = (int64_t *)malloc(video_track->n * sizeof *pts);
    skipped = (uint8_t *)calloc(video_track->n, 1);
    if (!pts || !skipped)
        goto fail;
    for (i = 0; i < video_track->n; i++)
        pts[i] = video_track->s[i].cts;
    qsort(pts, video_track->n, sizeof *pts, compare_i64);
    duration = seconds_of(pts[video_track->n - 1]) + 0.04;
    job.track = video_track;
    job.pts = pts;
    job.pts_count = video_track->n;
    job.skipped = skipped;
    ASND_Init();
    ASND_Pause(0);
    if (gx_start_video(mode, fb0, fb1) || run_start(0))
        goto fail;
    return 0;
fail:
    if (!play_error[0])
        play_error = "not enough memory";
    wii_player_close();
    return -1;
}

void wii_player_close(void)
{
    if (!running)
        return;
    run_stop();
    ASND_End();
    mmp4_close(&file);
    memset(&file, 0, sizeof file);
    free(moov);
    free(pts);
    free(skipped);
    free(job.data);
    moov = NULL;
    pts = NULL;
    skipped = NULL;
    memset(&job, 0, sizeof job);
    LWP_MutexDestroy(source_mutex);
    running = 0;
}
