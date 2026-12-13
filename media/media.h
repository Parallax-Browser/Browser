#ifndef MEDIA_H
#define MEDIA_H
#include <stddef.h>
#include <stdint.h>
typedef struct media media;
#define MEDIA_RATE 48000
media *media_open(const uint8_t *data, size_t n);
typedef struct { void *ctx; int (*read)(void *ctx, uint64_t off, uint8_t *buf, int cap); int64_t size; } media_source;
media *media_open_source(const media_source *s);
void   media_close(media *m);
void   media_info(const media *m, int *w, int *h, double *duration, int *has_video, int *has_audio);
const uint8_t *media_frame(media *m, double t, int w, int h);
int    media_audio(media *m, int16_t *out, int frames);
void   media_audio_seek(media *m, double t);
double media_audio_pos(const media *m);
int    media_can_play(const char *mime);
#endif
