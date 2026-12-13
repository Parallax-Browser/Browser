#ifndef MEDIA_BACKEND_H
#define MEDIA_BACKEND_H
#include "media.h"
typedef struct media_ops {
    void (*close)(media *m);
    void (*info)(const media *m, int *w, int *h, double *duration, int *has_video, int *has_audio);
    const uint8_t *(*frame)(media *m, double t, int w, int h);
    int (*audio)(media *m, int16_t *out, int frames);
    void (*audio_seek)(media *m, double t);
    double (*audio_pos)(const media *m);
} media_ops;
struct media { const media_ops *ops; };

media *native_open(const media_source *s);
int    native_can_play(const char *mime);
media *ff_open(const media_source *s);
int    ff_can_play(const char *mime);
#endif
