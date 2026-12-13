#ifndef CS_NEST_H
#define CS_NEST_H
#include <stddef.h>
int cs_has_nesting(const char *css, size_t n);
char *cs_flatten_nesting(const char *css, size_t n, size_t *len);
#endif
