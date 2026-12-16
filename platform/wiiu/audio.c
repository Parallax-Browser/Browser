#include "wiiu.h"
#include <coreinit/cache.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#define RING 16384

static struct { AXVoice *v[2]; int16_t *ring[2]; uint64_t written, played, zeroed; uint32_t last; int on, failed; } a;

static void frame_cb(void);
static void voice_setup(int c) {
    AXVoice *v = a.v[c];
    AXVoiceDeviceMixData mix[6];
    AXVoiceVeData ve = { 0x8000, 0 };
    AXVoiceOffsets o = { AX_VOICE_FORMAT_LPCM16, AX_VOICE_LOOP_ENABLED, 0, RING - 1, 0, a.ring[c] };
    AXVoiceSrc sr;
    memset(mix, 0, sizeof mix); memset(&sr, 0, sizeof sr);
    mix[c].bus[0].volume = 0x8000;
    sr.ratio = (uint32_t)((double)48000 / (double)AXGetInputSamplesPerSec() * 65536.0);
    AXVoiceBegin(v);
    AXSetVoiceType(v, 0);
    AXSetVoiceVe(v, &ve);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, mix);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, mix);
    AXSetVoiceOffsets(v, &o);
    AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_LINEAR);
    AXSetVoiceSrc(v, &sr);
    AXSetVoiceState(v, AX_VOICE_STATE_PLAYING);
    AXVoiceEnd(v);
}
static int open_audio(void) {
    if (a.on) return 1;
    if (a.failed) return 0;
    if (!AXIsInit()) AXInit();
    for (int c = 0; c < 2; c++) {
        a.ring[c] = memalign(0x40, RING * 2);
        if (!a.ring[c]) { a.failed = 1; return 0; }
        memset(a.ring[c], 0, RING * 2); DCFlushRange(a.ring[c], RING * 2);
        a.v[c] = AXAcquireVoice(20, NULL, NULL);
        if (!a.v[c]) { a.failed = 1; return 0; }
        voice_setup(c);
    }
    a.written = a.played = a.zeroed = 0; a.last = 0; a.on = 1;
    AXRegisterAppFrameCallback(frame_cb);
    return 1;
}
static void frame_cb(void) {
    AXVoiceOffsets o;
    uint32_t i, from, n;
    if (!a.on) return;
    AXGetVoiceOffsets(a.v[0], &o);
    a.played += (o.currentOffset + RING - a.last) % RING;
    a.last = o.currentOffset;
    if (a.written < a.played) a.written = a.played;
    n = (uint32_t)(a.played - a.zeroed);
    if (!n) return;
    if (n > RING) n = RING;
    from = (uint32_t)(a.zeroed % RING);
    for (i = 0; i < n; i++) { uint32_t k = (from + i) % RING; a.ring[0][k] = 0; a.ring[1][k] = 0; }
    a.zeroed = a.played;
    if (from + n <= RING) { DCFlushRange(a.ring[0] + from, n * 2); DCFlushRange(a.ring[1] + from, n * 2); }
    else { DCFlushRange(a.ring[0], RING * 2); DCFlushRange(a.ring[1], RING * 2); }
}
static void poll(void) {}
int wiiu_audio_queued(void) {
    if (!open_audio()) return RING;
    poll();
    return (int)(a.written - a.played);
}
int wiiu_audio_write(const int16_t *s, int frames) {
    if (!open_audio()) return 0;
    poll();
    if ((int)(a.written - a.played) + frames > RING - 1024) return 0;
    for (int i = 0; i < frames; i++) {
        uint32_t at = (uint32_t)((a.written + (uint64_t)i) % RING);
        a.ring[0][at] = s[2 * i]; a.ring[1][at] = s[2 * i + 1];
    }
    DCFlushRange(a.ring[0], RING * 2); DCFlushRange(a.ring[1], RING * 2);
    a.written += (uint64_t)frames;
    return frames;
}
void wiiu_audio_close(void) {
    if (!a.on) return;
    AXDeregisterAppFrameCallback(frame_cb); a.on = 0;
    for (int c = 0; c < 2; c++) {
        AXVoiceBegin(a.v[c]); AXSetVoiceState(a.v[c], AX_VOICE_STATE_STOPPED); AXVoiceEnd(a.v[c]); AXFreeVoice(a.v[c]);
        free(a.ring[c]);
    }
    memset(&a, 0, sizeof a);
}

long wiiu_audio_total(void) { return a.on ? (long)a.played : -1; }
