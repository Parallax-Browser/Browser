#ifndef MINIAV_WIIU_HWDEC_H
#define MINIAV_WIIU_HWDEC_H
#include <stddef.h>
#include <stdint.h>
#include "m264.h"
typedef struct whd whd;
whd *whd_open(const uint8_t *avcc, size_t avcc_size, int width, int height);
void whd_close(whd *h);
int whd_feed(whd *h, const uint8_t *sample, size_t size, int nal_len, int sync);
int whd_next(whd *h, m264_frame *out);
void whd_flush(whd *h);
long whd_stats(int which);
#endif
