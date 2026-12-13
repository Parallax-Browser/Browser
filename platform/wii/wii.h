#ifndef PARALLAX_WII_H
#define PARALLAX_WII_H
#include <stddef.h>
void plat_wii_init(void);
void plat_wii_stir(const void *data, size_t n);
void plat_wii_random(void *out, size_t n);
#endif
