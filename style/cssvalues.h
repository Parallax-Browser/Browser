#ifndef CS_VALUES_H
extern float cs_zoom;
#define CS_VALUES_H
#include "style.h"
typedef struct { double fs, rem, vw, vh; } cs_calc_ctx;
int cs_calc_eval(const char *expr, const cs_calc_ctx *c, double *px, double *pct);
int cs_calc_valid(const char *expr, int *uses_pct);

uint32_t cs_var_layer(cs_set *s, uint32_t parent, const uint32_t *pairs, uint32_t npairs);
const char *cs_var_lookup(const cs_set *s, uint32_t env, const char *name);
int cs_var_subst(const cs_set *s, uint32_t env, const char *text, strbuf *out);
void cs_var_free(cs_set *s);
uint32_t cs_map_get(const cs_map *m, const void *key, uint32_t len);
void cs_map_put(cs_map *m, const void *key, uint32_t len, uint32_t val);
void cs_map_free(cs_map *m);
#endif
