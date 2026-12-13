#ifndef PARALLAX_WII_STREAM_H
#define PARALLAX_WII_STREAM_H
#include <stdint.h>
typedef struct wstream wstream;
wstream *wstream_open(const char *url, const char *ua, char *err, int errcap);
uint64_t wstream_size(const wstream *s);
int      wstream_read(wstream *s, uint64_t off, void *dst, uint32_t len);
const char *wstream_error(const wstream *s);
void     wstream_close(wstream *s);
#endif
