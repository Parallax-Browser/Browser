#include "media.h"
media *media_open_source(const media_source *s) { (void)s; return 0; }
media *media_open(const uint8_t *d, size_t n) { (void)d; (void)n; return 0; }
void media_close(media *m) { (void)m; }
void media_info(const media *m, int *w, int *h, double *dur, int *v, int *a) { (void)m; *w = *h = *v = *a = 0; *dur = 0; }
const uint8_t *media_frame(media *m, double t, int w, int h) { (void)m; (void)t; (void)w; (void)h; return 0; }
int media_audio(media *m, int16_t *out, int frames) { (void)m; (void)out; (void)frames; return 0; }
void media_audio_seek(media *m, double t) { (void)m; (void)t; }
double media_audio_pos(const media *m) { (void)m; return 0; }
int media_can_play(const char *mime) { (void)mime; return 0; }
#include "mse.h"
mse   *mse_new(void) { return 0; }
media *mse_media(mse *s) { (void)s; return 0; }
void   mse_release(mse *s) { (void)s; }
int    mse_type_supported(const char *mime) { (void)mime; return 0; }
int    mse_add_buffer(mse *s, const char *mime) { (void)s; (void)mime; return -1; }
int    mse_append(mse *s, int b, const uint8_t *d, size_t n) { (void)s; (void)b; (void)d; (void)n; return -1; }
void   mse_abort(mse *s, int b) { (void)s; (void)b; }
void   mse_remove(mse *s, int b, double from, double to) { (void)s; (void)b; (void)from; (void)to; }
int    mse_buffered(const mse *s, int b, double *r, int max) { (void)s; (void)b; (void)r; (void)max; return 0; }
void   mse_end(mse *s, int ended) { (void)s; (void)ended; }
void   mse_set_duration(mse *s, double d) { (void)s; (void)d; }
double mse_duration(const mse *s) { (void)s; return 0; }
int    mse_media_ended(const media *m) { (void)m; return 0; }
double media_buffered_end(const media *m, double t) { (void)m; (void)t; return 1e18; }
