#ifndef PARALLAX_WII_RANDOM_H
#define PARALLAX_WII_RANDOM_H
#include <stddef.h>
long getrandom(void *buf, size_t n, unsigned flags);
#endif
