#ifndef NATIVE_INT_H
#define NATIVE_INT_H
#include "media_backend.h"
#include "../third_party/miniav/include/m264.h"
#include "../third_party/miniav/include/maac.h"
#include "../third_party/miniav/include/mmp4.h"
typedef struct native native;
struct mse_cfg { uint8_t extra[1024]; size_t extra_size; int nal_len, width, height; };
enum { K_MP4, K_MP3, K_ADTS };

struct native {
    media base; media_source src; int kind;
    uint8_t *moov; mmp4 mp4; const mmp4_track *vt, *at;
    m264 *vdec; void *hw; int hw_off; uint8_t *vbuf; uint32_t vcap; size_t vsample, vout; size_t nalpos, nallen;
    double *pts;
    int drained, pending;
    uint8_t *yuv; int yw, yh, matrix, full; size_t shown; int have_shown;
    uint8_t *rgba; int rw, rh, dirty;
    uint32_t *xmap; int xmap_w, xmap_src;
    maac *adec; size_t asample; void *mp3; uint64_t apos_byte, abase; uint32_t bitrate, rate;
    int16_t pcm[MAAC_FRAME_SAMPLES * MAAC_MAX_CHANNELS]; int16_t st[1152 * 2]; int st_n; double st_pos; double clock;
    uint8_t *abuf; uint32_t acap;
    int w, h; double duration; uint64_t data_start;
    int frag, ended; media_source asrc; mmp4_track vtrk, atrk; uint8_t *vcfg, *acfg; int vcur, acur; const struct mse_cfg *cfgs; double last_t;
};

void native_free(native *n);
void native_prepare(native *n);
int  native_video_setup(native *n);
void native_video_seek(native *n, double t, int back);
#endif
