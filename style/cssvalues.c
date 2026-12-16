#include "cssvalues.h"
#include "../core/mem.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { double px, pct, num; int is_num; } cval;
typedef struct { const char *p; const cs_calc_ctx *c; int depth, bad, has_pct; } cpars;
static const char *skip(const char *p) { for (;;) { while (isspace((unsigned char)*p)) p++; if (p[0] == '/' && p[1] == '*') { const char *e = strstr(p + 2, "*/"); p = e ? e + 2 : p + strlen(p); continue; } return p; } }
static cval c_sum(cpars *q);
static double c_mag(const cpars *q, cval v) { return v.is_num ? v.num : v.px + v.pct * q->c->vw / 100.0; }
static cval c_value(cpars *q) {
    cval v = { 0, 0, 0, 0 }; q->p = skip(q->p);
    if (++q->depth > 24) { q->bad = 1; return v; }
    const char *p = q->p;
    if (*p == '(') { q->p = p + 1; v = c_sum(q); q->p = skip(q->p); if (*q->p == ')') q->p++; else q->bad = 1; }
    else if (isalpha((unsigned char)*p) || (*p == '-' && isalpha((unsigned char)p[1]))) {
        char fn[16]; size_t n = 0; while (isalnum((unsigned char)*p) || *p == '-') { if (n + 1 < sizeof fn) fn[n++] = (char)tolower((unsigned char)*p); p++; } fn[n] = 0;
        const char *f = fn; if (!strncmp(f, "-webkit-", 8)) f += 8; else if (!strncmp(f, "-moz-", 5)) f += 5;
        if (*p != '(') { if (!strcmp(f, "pi")) { v.num = 3.14159265358979323846; v.is_num = 1; q->p = p; } else q->bad = 1; }
        else {
            q->p = p + 1; cval a[8]; int na = 0;
            while (na < 8) { q->p = skip(q->p); if (!strncasecmp(q->p, "none", 4)) { q->p += 4; a[na].is_num = -1; a[na].px = a[na].pct = a[na].num = 0; na++; } else a[na++] = c_sum(q); q->p = skip(q->p); if (*q->p != ',') break; q->p++; }
            if (*q->p == ')') q->p++; else q->bad = 1;
            if (!strcmp(f, "calc") && na == 1) v = a[0];
            else if ((!strcmp(f, "min") || !strcmp(f, "max")) && na >= 1) { int mx = f[1] == 'a'; v = a[0]; for (int i = 1; i < na; i++) if (mx ? c_mag(q, a[i]) > c_mag(q, v) : c_mag(q, a[i]) < c_mag(q, v)) v = a[i]; }
            else if (!strcmp(f, "clamp") && na == 3) { v = a[1]; if (a[2].is_num != -1 && c_mag(q, v) > c_mag(q, a[2])) v = a[2]; if (a[0].is_num != -1 && c_mag(q, v) < c_mag(q, a[0])) v = a[0]; }
            else if ((!strcmp(f, "abs") || !strcmp(f, "round")) && na >= 1) { v = a[na > 1 && f[0] == 'r' && !a[0].px && !a[0].num ? 1 : 0]; if (f[0] == 'a') { if (c_mag(q, v) < 0) { v.px = -v.px; v.pct = -v.pct; v.num = -v.num; } } else { v.px = round(v.px); v.num = round(v.num); } }
            else q->bad = 1;
        }
    } else {
        char *e; double x = strtod(p, &e); if (e == p) { q->bad = 1; return v; }
        p = e;
        if (*p == '%') { v.pct = x; q->has_pct = 1; p++; }
        else {
            char u[8]; size_t n = 0; while (isalpha((unsigned char)*p)) { if (n + 1 < sizeof u) u[n++] = (char)tolower((unsigned char)*p); p++; } u[n] = 0;
            const cs_calc_ctx *c = q->c;
            if (!n) { v.num = x; v.is_num = 1; }
            else if (!strcmp(u, "px")) v.px = x * cs_zoom; else if (!strcmp(u, "em")) v.px = x * c->fs; else if (!strcmp(u, "rem")) v.px = x * c->rem;
            else if (!strcmp(u, "ex") || !strcmp(u, "ch")) v.px = x * c->fs * 0.5;
            else if (!strcmp(u, "vw") || !strcmp(u, "dvw") || !strcmp(u, "svw") || !strcmp(u, "lvw")) v.px = x * c->vw / 100 * cs_zoom;
            else if (!strcmp(u, "vh") || !strcmp(u, "dvh") || !strcmp(u, "svh") || !strcmp(u, "lvh")) v.px = x * c->vh / 100 * cs_zoom;
            else if (!strcmp(u, "vmin")) v.px = x * (c->vw < c->vh ? c->vw : c->vh) / 100 * cs_zoom; else if (!strcmp(u, "vmax")) v.px = x * (c->vw > c->vh ? c->vw : c->vh) / 100 * cs_zoom;
            else if (!strcmp(u, "pt")) v.px = x * 96 / 72 * cs_zoom; else if (!strcmp(u, "pc")) v.px = x * 16 * cs_zoom; else if (!strcmp(u, "in")) v.px = x * 96 * cs_zoom; else if (!strcmp(u, "cm")) v.px = x * 96 / 2.54 * cs_zoom; else if (!strcmp(u, "mm")) v.px = x * 96 / 25.4 * cs_zoom; else if (!strcmp(u, "q")) v.px = x * 96 / 101.6;
            else q->bad = 1;
        }
        q->p = p;
    }
    q->depth--; return v;
}
static cval c_prod(cpars *q) {
    cval a = c_value(q);
    for (;;) {
        q->p = skip(q->p); char op = *q->p; if (op != '*' && op != '/') return a; q->p++;
        cval b = c_value(q); if (q->bad) return a;
        if (op == '*') { if (a.is_num) { double k = a.num; a = b; if (b.is_num) a.num *= k; else { a.px *= k; a.pct *= k; } } else if (b.is_num) { a.px *= b.num; a.pct *= b.num; } else q->bad = 1; }
        else { if (!b.is_num || b.num == 0) { q->bad = 1; return a; } if (a.is_num) a.num /= b.num; else { a.px /= b.num; a.pct /= b.num; } }
    }
}
static cval c_sum(cpars *q) {
    cval a = c_prod(q);
    for (;;) {
        const char *p = skip(q->p); if (*p != '+' && *p != '-') return a; char op = *p; q->p = p + 1;
        cval b = c_prod(q); if (q->bad) return a; double k = op == '+' ? 1 : -1;
        if (a.is_num && b.is_num) a.num += k * b.num;
        else { if (a.is_num) { if (a.num != 0) q->bad = 1; a.is_num = 0; } if (b.is_num && b.num != 0) q->bad = 1; a.px += k * b.px; a.pct += k * b.pct; }
    }
}
static int run(const char *expr, const cs_calc_ctx *c, double *px, double *pct, int *has_pct) {
    cpars q = { expr, c, 0, 0, 0 }; cval v = c_value(&q);
    if (q.bad || *skip(q.p)) return 0;
    *px = v.is_num == 1 ? v.num : v.px; *pct = v.pct; if (has_pct) *has_pct = q.has_pct;
    if (!(*px == *px)) *px = 0; if (!(*pct == *pct)) *pct = 0;
    if (*px > 1e7) *px = 1e7; if (*px < -1e7) *px = -1e7; if (*pct > 1e6) *pct = 1e6; if (*pct < -1e6) *pct = -1e6;
    return 1;
}
int cs_calc_eval(const char *expr, const cs_calc_ctx *c, double *px, double *pct) { return run(expr, c, px, pct, 0); }
int cs_calc_valid(const char *expr, int *uses_pct) { static const cs_calc_ctx c = { 16, 16, 800, 600 }; double a, b; return run(expr, &c, &a, &b, uses_pct); }

typedef struct { uint32_t hash, off, len, val; } cs_slot;
static uint32_t hbytes(const void *k, uint32_t n) { const uint8_t *p = k; uint32_t h = 2166136261u; while (n--) h = (h ^ *p++) * 16777619u; return h ? h : 1; }
uint32_t cs_map_get(const cs_map *m, const void *key, uint32_t len) {
    if (!m->cap) return 0; uint32_t h = hbytes(key, len);
    for (uint32_t i = h & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) {
        const cs_slot *s = (const cs_slot *)m->slots + i; if (!s->hash) return 0;
        if (s->hash == h && s->len == len && !memcmp(m->keys.data + s->off, key, len)) return s->val;
    }
}
void cs_map_put(cs_map *m, const void *key, uint32_t len, uint32_t val) {
    if ((m->n + 1) * 4 >= m->cap * 3) {
        uint32_t nc = m->cap ? m->cap * 2 : 64; cs_slot *ns = mem_region(MEM_STYLE, (size_t)nc * sizeof(cs_slot)); if (!ns) return; memset(ns, 0, (size_t)nc * sizeof(cs_slot));
        for (uint32_t i = 0; i < m->cap; i++) { cs_slot s = ((cs_slot *)m->slots)[i]; if (!s.hash) continue; uint32_t j = s.hash & (nc - 1); while (ns[j].hash) j = (j + 1) & (nc - 1); ns[j] = s; }
        if (m->slots) mem_region_free(MEM_STYLE, m->slots, (size_t)m->cap * sizeof(cs_slot)); m->slots = ns; m->cap = nc;
    }
    if (!m->keys.len) { m->keys.tag = MEM_STYLE; }
    uint32_t h = hbytes(key, len), j = h & (m->cap - 1); while (((cs_slot *)m->slots)[j].hash) j = (j + 1) & (m->cap - 1);
    cs_slot *s = (cs_slot *)m->slots + j; s->hash = h; s->off = m->keys.len; s->len = len; s->val = val; strbuf_append(&m->keys, key, len); m->n++;
}
void cs_map_free(cs_map *m) { if (m->slots) mem_region_free(MEM_STYLE, m->slots, (size_t)m->cap * sizeof(cs_slot)); strbuf_free(&m->keys); memset(m, 0, sizeof *m); }

typedef struct { uint32_t parent, first, n; } vlayer;
typedef struct { uint32_t hash, name, val; } vent;
static const vlayer *layer(const cs_set *s, uint32_t id) { return vec_at(&s->vlayers, sizeof(vlayer), id - 1); }
static const vent *find_own(const cs_set *s, const vlayer *l, const char *name, uint32_t h) {
    const vent *e = (const vent *)s->vents.data + l->first; uint32_t lo = 0, hi = l->n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (e[m].hash < h) lo = m + 1; else hi = m; }
    for (; lo < l->n && e[lo].hash == h; lo++) if (!strcmp(cs_extra(s, e[lo].name), name)) return &e[lo];
    return 0;
}
static const char *lookup_h(const cs_set *s, uint32_t env, const char *name, uint32_t h) {
    for (int d = 0; env && d < 1024; d++) { const vlayer *l = layer(s, env); const vent *e = find_own(s, l, name, h); if (e) return e->val ? (const char *)s->varpool.data + e->val : 0; env = l->parent; }
    return 0;
}
const char *cs_var_lookup(const cs_set *s, uint32_t env, const char *name) { return lookup_h(s, env, name, hbytes(name, (uint32_t)strlen(name))); }

typedef struct { const cs_set *s; uint32_t env; const uint32_t *pairs; uint32_t npairs; int depth; const cs_map *idx; } sub_ctx;
static int subst(sub_ctx *c, const char *t, strbuf *out);
static int resolve(sub_ctx *c, const char *name, strbuf *out) {
    uint32_t hit = c->idx ? cs_map_get(c->idx, name, (uint32_t)strlen(name)) : 0;
    if (hit) { uint32_t i = hit - 1;
        if (c->depth > 16) return 0; c->depth++; int ok = subst(c, cs_extra(c->s, c->pairs[2 * i + 1]), out); c->depth--; return ok; }
    const char *v = cs_var_lookup(c->s, c->env, name); if (!v) return 0; strbuf_append_cstr(out, v); return 1;
}
static int subst(sub_ctx *c, const char *t, strbuf *out) {
    const char *p = t, *from = t;
    while (*p) {
        if (*p == '"' || *p == '\'') { char q = *p++; while (*p && *p != q) { if (*p == '\\' && p[1]) p++; p++; } if (*p) p++; continue; }
        if ((*p == 'v' || *p == 'V') && !strncasecmp(p, "var(", 4) && (p == t || !(isalnum((unsigned char)p[-1]) || p[-1] == '-' || p[-1] == '_'))) {
            strbuf_append(out, from, (uint32_t)(p - from)); p += 4; while (isspace((unsigned char)*p)) p++;
            const char *a = p; while (*p && *p != ',' && *p != ')' && !isspace((unsigned char)*p)) p++;
            char name[160]; size_t n = (size_t)(p - a); if (n >= sizeof name || n < 2) return 0; memcpy(name, a, n); name[n] = 0;
            while (isspace((unsigned char)*p)) p++;
            const char *fb = 0, *fe = 0;
            if (*p == ',') { fb = ++p; }
            int depth = 1; while (*p) { if (*p == '"' || *p == '\'') { char q = *p++; while (*p && *p != q) { if (*p == '\\' && p[1]) p++; p++; } if (*p) p++; continue; } if (*p == '(') depth++; else if (*p == ')' && !--depth) break; p++; }
            fe = p; if (*p == ')') p++;
            if (out->len > 16384) return 0;
            uint32_t mark = out->len;
            if (!resolve(c, name, out)) {
                strbuf_truncate(out, mark); if (!fb || c->depth > 16) return 0;
                size_t fl = (size_t)(fe - fb); char *copy = malloc(fl + 1); if (!copy) return 0; memcpy(copy, fb, fl); copy[fl] = 0;
                c->depth++; int ok = subst(c, copy, out); c->depth--; free(copy); if (!ok) return 0;
            }
            from = p; continue;
        }
        p++;
    }
    strbuf_append(out, from, (uint32_t)(p - from)); return out->len <= 16384;
}
int cs_var_subst(const cs_set *s, uint32_t env, const char *text, strbuf *out) { sub_ctx c = { s, env, 0, 0, 0, 0 }; return subst(&c, text, out); }

static int cmp_vent(const void *a, const void *b) { const vent *x = a, *y = b; return x->hash < y->hash ? -1 : x->hash > y->hash ? 1 : x->name < y->name ? -1 : x->name > y->name; }
uint32_t cs_var_layer(cs_set *s, uint32_t parent, const uint32_t *pairs, uint32_t npairs) {
    if (!npairs) return parent;
    strbuf key; strbuf_init(&key, MEM_STYLE); strbuf_append(&key, (const char *)&parent, 4); strbuf_append(&key, (const char *)pairs, npairs * 8);
    uint32_t id = cs_map_get(&s->layermap, key.data, key.len);
    if (!id) {
        if (!s->varpool.len) strbuf_append(&s->varpool, "", 1);
        vec ents; vec_init(&ents, MEM_STYLE); cs_map seen; memset(&seen, 0, sizeof seen);
        for (uint32_t i = npairs; i-- > 0;) { const char *name = cs_extra(s, pairs[2 * i]); uint32_t nl = (uint32_t)strlen(name); if (!cs_map_get(&seen, name, nl)) cs_map_put(&seen, name, nl, i + 1); }
        for (uint32_t i = npairs; i-- > 0;) {
            const char *name = cs_extra(s, pairs[2 * i]); uint32_t nl = (uint32_t)strlen(name);
            if (cs_map_get(&seen, name, nl) != i + 1) continue;
            strbuf val; strbuf_init(&val, MEM_STYLE); sub_ctx c = { s, parent, pairs, npairs, 0, &seen }; int ok = subst(&c, cs_extra(s, pairs[2 * i + 1]), &val);
            vent *e = vec_push(&ents, sizeof(vent)); if (e) { e->hash = hbytes(name, nl); e->name = pairs[2 * i]; e->val = 0; if (ok) { e->val = s->varpool.len; strbuf_append(&s->varpool, val.len ? strbuf_cstr(&val) : "", val.len); strbuf_append(&s->varpool, "", 1); } }
            strbuf_free(&val);
        }
        cs_map_free(&seen);
        if (ents.len > 1) qsort(ents.data, ents.len, sizeof(vent), cmp_vent);
        vlayer *l = vec_push(&s->vlayers, sizeof(vlayer));
        if (l) { l->parent = parent; l->first = s->vents.len; l->n = ents.len; for (uint32_t i = 0; i < ents.len; i++) { vent *d = vec_push(&s->vents, sizeof(vent)); if (d) *d = ((vent *)ents.data)[i]; else l->n = i; }
            id = s->vlayers.len; cs_map_put(&s->layermap, key.data, key.len, id); }
        else id = parent;
        vec_free(&ents, sizeof(vent));
    }
    strbuf_free(&key); return id;
}
void cs_var_free(cs_set *s) { vec_free(&s->vlayers, sizeof(vlayer)); vec_free(&s->vents, sizeof(vent)); strbuf_free(&s->varpool); cs_map_free(&s->layermap); cs_map_free(&s->expmap); vec_free(&s->exps, 8); vec_free(&s->xdecls, sizeof(cdecl_t)); }
