#ifndef PARALLAX_WIIU_H
#define PARALLAX_WIIU_H
#include <stddef.h>
#include <stdint.h>
void plat_wiiu_init(void);
void plat_wiiu_stir(const void *data, size_t n);
void plat_wiiu_random(void *out, size_t n);
void *wiiu_code_alloc(uint32_t n);
int wiiu_code_write(void *dst, const void *src, uint32_t n);
void wiiu_code_free(void *p, uint32_t n);
int wiiu_code_available(void);
int wiiu_audio_queued(void);
int wiiu_audio_write(const int16_t *stereo, int frames);
void wiiu_audio_close(void);
long wiiu_audio_total(void);
#endif
