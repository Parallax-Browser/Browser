#include "es3_int.h"
#include "../core/mem.h"
#include "../platform/platform.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *jalloc(JS *J, size_t n) {
    void *p = calloc(1, n);
    if (!p) return 0;
    J->heap_bytes += n; mem_track(MEM_JS, (ptrdiff_t)n);
    return p;
}
static void *jrealloc(JS *J, void *p, size_t old, size_t n) {
    void *q = realloc(p, n);
    if (!q && n) return 0;
    if (n > old) memset((char *)q + old, 0, n - old);
    J->heap_bytes += n; J->heap_bytes -= old; mem_track(MEM_JS, (ptrdiff_t)n - (ptrdiff_t)old);
    return q;
}
static void jfree(JS *J, void *p, size_t n) {
    free(p); J->heap_bytes -= n; mem_track(MEM_JS, -(ptrdiff_t)n);
}
static void link_gc(JS *J, gch *g, uint8_t kind) { g->kind = kind; g->next = J->all; J->all = g; }

static uint32_t hash16(const uint16_t *s, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= s[i]; h *= 16777619u; }
    return h ? h : 1;
}
jstr *js_str_new(JS *J, const uint16_t *s, uint32_t len) {
    jstr *r = jalloc(J, sizeof(jstr) + (size_t)len * 2);
    if (!r) return 0;
    link_gc(J, &r->h, K_STR);
    r->len = len; if (len) memcpy(r->s, s, (size_t)len * 2);
    return r;
}
jstr *js_utf16_from_utf8(JS *J, const char *s, uint32_t n) {
    uint16_t stackbuf[128], *buf = n <= 128 ? stackbuf : malloc((size_t)n * 2 + 2);
    if (!buf) return 0;
    uint32_t o = 0;
    for (uint32_t i = 0; i < n;) {
        uint32_t c = (unsigned char)s[i], need = 0, cp;
        if (c < 0x80) { cp = c; need = 0; }
        else if (c >= 0xC2 && c < 0xE0) { cp = c & 31; need = 1; }
        else if (c >= 0xE0 && c < 0xF0) { cp = c & 15; need = 2; }
        else if (c >= 0xF0 && c < 0xF5) { cp = c & 7; need = 3; }
        else { cp = 0xFFFD; need = 0; }
        i++;
        uint32_t k = 0;
        for (; k < need && i < n && (((unsigned char)s[i]) & 0xC0) == 0x80; k++, i++) cp = (cp << 6) | ((unsigned char)s[i] & 63);
        if (k != need) cp = 0xFFFD;
        else if ((need == 2 && cp < 0x800) || (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) cp = 0xFFFD;
        if (cp >= 0x10000) { cp -= 0x10000; buf[o++] = (uint16_t)(0xD800 + (cp >> 10)); buf[o++] = (uint16_t)(0xDC00 + (cp & 1023)); }
        else buf[o++] = (uint16_t)cp;
    }
    jstr *r = js_str_new(J, buf, o);
    if (buf != stackbuf) free(buf);
    return r;
}
jstr *js_str_utf8(JS *J, const char *s, uint32_t n) { return js_utf16_from_utf8(J, s, n); }
jstr *js_str_ascii(JS *J, const char *s) { return js_utf16_from_utf8(J, s, (uint32_t)strlen(s)); }
uint32_t js_str_to_utf8(const jstr *s, char *buf, uint32_t cap) {
    uint32_t o = 0;
    for (uint32_t i = 0; i < s->len; i++) {
        uint32_t c = s->s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s->len && s->s[i + 1] >= 0xDC00 && s->s[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s->s[i + 1] - 0xDC00); i++;
        }
        uint8_t b[4]; uint32_t n;
        if (c < 0x80) { b[0] = (uint8_t)c; n = 1; }
        else if (c < 0x800) { b[0] = 0xC0 | (uint8_t)(c >> 6); b[1] = 0x80 | (uint8_t)(c & 63); n = 2; }
        else if (c < 0x10000) { b[0] = 0xE0 | (uint8_t)(c >> 12); b[1] = 0x80 | (uint8_t)((c >> 6) & 63); b[2] = 0x80 | (uint8_t)(c & 63); n = 3; }
        else { b[0] = 0xF0 | (uint8_t)(c >> 18); b[1] = 0x80 | (uint8_t)((c >> 12) & 63); b[2] = 0x80 | (uint8_t)((c >> 6) & 63); b[3] = 0x80 | (uint8_t)(c & 63); n = 4; }
        if (buf && o + n <= cap) memcpy(buf + o, b, n);
        o += n;
    }
    return o;
}
jstr *js_str_concat(JS *J, jstr *a, jstr *b) {
    if (!a->len) return b;
    if (!b->len) return a;
    if ((uint64_t)a->len + b->len > 0x3FFFFFFFu) return 0;
    jstr *r = jalloc(J, sizeof(jstr) + ((size_t)a->len + b->len) * 2);
    if (!r) return 0;
    link_gc(J, &r->h, K_STR);
    r->len = a->len + b->len;
    memcpy(r->s, a->s, (size_t)a->len * 2); memcpy(r->s + a->len, b->s, (size_t)b->len * 2);
    return r;
}
struct ropebuf { uint32_t refs, cap, used; uint16_t d[]; };
#define ROPE_MIN 256
static void rope_release(JS *J, jrope *r) {
    struct ropebuf *b = r->buf;
    if (b && !--b->refs) jfree(J, b, sizeof *b + (size_t)b->cap * 2);
    jfree(J, r, sizeof *r);
}
jstr *js_rope_flat(jrope *r) {
    if (!r->flat) {
        JS *J = r->J;
        jstr *f = jalloc(J, sizeof(jstr) + (size_t)r->len * 2);
        if (!f) { static jstr empty; return &empty; }
        link_gc(J, &f->h, K_STR); f->len = r->len; memcpy(f->s, r->buf->d, (size_t)r->len * 2); r->flat = f;
    }
    return r->flat;
}
int js_concat(JS *J, jv a, jv b, jv *out) {
    uint32_t la = jv_strlen(a), lb = jv_strlen(b);
    if (!la) { *out = b; return 0; }
    if (!lb) { *out = a; return 0; }
    if ((uint64_t)la + lb > 0x0FFFFFFFu) return 1;
    if (la + lb < ROPE_MIN) { jstr *c = js_str_concat(J, jv_str(a), jv_str(b)); if (!c) return 1; *out = jv_fromstr(c); return 0; }
    jstr *bs = jv_str(b);
    gch *ga = (gch *)(uintptr_t)JV_PAY(a); jrope *ra = ga->kind == K_ROPE ? (jrope *)ga : 0;
    jrope *r = jalloc(J, sizeof *r); if (!r) return 1;
    struct ropebuf *buf = ra ? ra->buf : 0;
    if (buf && buf->used == la && buf->cap - buf->used >= lb) buf->refs++;
    else {
        uint32_t cap = (la + lb) + (la + lb) / 2 + 64;
        buf = jalloc(J, sizeof *buf + (size_t)cap * 2);
        if (!buf) { jfree(J, r, sizeof *r); return 1; }
        buf->refs = 1; buf->cap = cap;
        memcpy(buf->d, ra ? ra->buf->d : jv_str(a)->s, (size_t)la * 2);
    }
    memcpy(buf->d + la, bs->s, (size_t)lb * 2); buf->used = la + lb;
    r->buf = buf; r->len = la + lb; r->J = J; link_gc(J, &r->h, K_ROPE);
    *out = JV_BOX(JT_STR, (uintptr_t)r); return 0;
}
static int str_eq(const jstr *a, const jstr *b) {
    return a == b || (a->len == b->len && a->hash == b->hash && !((a->h.flags ^ b->h.flags) & (SF_BIG | SF_BIGNEG)) && !memcmp(a->s, b->s, (size_t)a->len * 2));
}
jstr *js_intern_find(JS *J, const uint16_t *s, uint32_t len) {
    if (!J->icap) return 0;
    uint32_t h = hash16(s, len);
    for (jstr *p = J->itab[h & (J->icap - 1)]; p; p = p->inext) if (p->hash == h && p->len == len && !(p->h.flags & (SF_BIG | SF_BIGNEG | SF_SYMBOL)) && !memcmp(p->s, s, (size_t)len * 2)) return p;
    return 0;
}
jstr *js_intern(JS *J, jstr *s) {
    if (!s || s->h.flags & SF_INTERN) return s;
    if (!s->hash) s->hash = hash16(s->s, s->len);
    if (J->icount * 2 >= J->icap) {
        uint32_t nc = J->icap ? J->icap * 2 : 1024;
        jstr **nt = calloc(nc, sizeof *nt);
        if (!nt) return s;
        for (uint32_t i = 0; i < J->icap; i++)
            for (jstr *p = J->itab[i], *nx; p; p = nx) { nx = p->inext; uint32_t b = p->hash & (nc - 1); p->inext = nt[b]; nt[b] = p; }
        free(J->itab); J->itab = nt; J->icap = nc;
    }
    uint32_t b = s->hash & (J->icap - 1);
    for (jstr *p = J->itab[b]; p; p = p->inext) if (str_eq(p, s)) return p;
    s->h.flags |= SF_INTERN; s->inext = J->itab[b]; J->itab[b] = s; J->icount++;
    return s;
}
jstr *js_big_intern(JS *J, const uint16_t *limbs, uint32_t n, int neg) {
    jstr *r = js_str_new(J, limbs, n); if (!r) return 0;
    r->h.flags = SF_BIG | (neg ? SF_BIGNEG : 0); r->hash = hash16(limbs, n) ^ (neg ? 0x5a5a5a5au : 0xa5a5a5a5u); if (!r->hash) r->hash = 1;
    return js_intern(J, r);
}
jstr *js_intern_cstr(JS *J, const char *s) { jstr *r = js_str_ascii(J, s); return r ? js_intern(J, r) : 0; }
int js_str_index(const jstr *s, uint32_t *out) {
    if (!s->len || s->len > 10) return 0;
    if (s->s[0] == '0') { if (s->len == 1) { *out = 0; return 1; } return 0; }
    uint64_t v = 0;
    for (uint32_t i = 0; i < s->len; i++) { if (s->s[i] < '0' || s->s[i] > '9') return 0; v = v * 10 + (s->s[i] - '0'); }
    if (v >= 0xFFFFFFFFull) return 0;
    *out = (uint32_t)v; return 1;
}
jstr *js_str_from_index(JS *J, uint32_t i) {
    if (i < 10 && J->digits[i]) return J->digits[i];
    char b[16]; snprintf(b, sizeof b, "%u", i);
    return js_intern_cstr(J, b);
}

jobj *js_obj_new(JS *J, jobj *proto, uint8_t cls) {
    jobj *o = jalloc(J, sizeof(jobj));
    if (!o) return 0;
    link_gc(J, &o->h, K_OBJ);
    o->cls = cls; o->proto = proto; o->prim = JV_UNDEF;
    return o;
}
static void hrebuild(JS *J, jobj *o) {
    if (o->np <= 8) { if (o->hidx) { jfree(J, o->hidx, (size_t)o->hcap * 4); o->hidx = 0; o->hcap = 0; } return; }
    uint32_t hc = 16; while (hc < o->np * 2) hc <<= 1;
    uint32_t *h = jalloc(J, (size_t)hc * 4);
    if (!h) return;
    for (uint32_t i = 0; i < o->np; i++) {
        uint32_t k = (o->props[i].key->hash * 2654435761u) & (hc - 1);
        while (h[k]) k = (k + 1) & (hc - 1);
        h[k] = i + 1;
    }
    if (o->hidx) jfree(J, o->hidx, (size_t)o->hcap * 4);
    o->hidx = h; o->hcap = hc;
}
void js_free_index(JS *J, jobj *o) { jfree(J, o->hidx, (size_t)o->hcap * 4); o->hidx = 0; o->hcap = 0; }
prop *js_find_own(jobj *o, jstr *key) {
    if (o->hidx) {
        uint32_t k = (key->hash * 2654435761u) & (o->hcap - 1);
        while (o->hidx[k]) { prop *p = &o->props[o->hidx[k] - 1]; if (p->key == key) return p; k = (k + 1) & (o->hcap - 1); }
        return 0;
    }
    for (uint32_t i = 0; i < o->np; i++) if (o->props[i].key == key) return &o->props[i];
    return 0;
}
static prop *add_prop(JS *J, jobj *o, jstr *key, jv v, uint8_t flags) {
    if (o->np == o->cap) {
        uint32_t nc = o->cap ? o->cap * 2 : 4;
        prop *np = jrealloc(J, o->props, (size_t)o->cap * sizeof(prop), (size_t)nc * sizeof(prop));
        if (!np) return 0;
        o->props = np; o->cap = nc;
    }
    prop *p = &o->props[o->np++];
    p->key = key; p->val = v; p->flags = flags;
    if (o->np > 8 && (!o->hidx || o->np * 2 > o->hcap)) hrebuild(J, o);
    else if (o->hidx) {
        uint32_t k = (key->hash * 2654435761u) & (o->hcap - 1);
        while (o->hidx[k]) k = (k + 1) & (o->hcap - 1);
        o->hidx[k] = o->np;
    }
    return p;
}
void js_del_prop(JS *J, jobj *o, prop *p);
static void del_prop(JS *J, jobj *o, prop *p) {
    uint32_t i = (uint32_t)(p - o->props);
    memmove(p, p + 1, (size_t)(o->np - i - 1) * sizeof(prop));
    o->np--;
    if (o->hidx) hrebuild(J, o);
}
static void ensure_func_proto(JS *J, jobj *o) {
    if (o->cls != C_FUNCTION || !o->code || js_find_own(o, J->a_prototype)) return;
    int f = o->code->flags, gen = f & FN_GEN;
    if (!gen && (f & (FN_ARROW | FN_METHOD | FN_ASYNC | FN_CTOR))) return;
    jobj *p = js_obj_new(J, gen ? ((f & FN_ASYNC) ? J->asyncgenproto : J->genproto) : J->objproto, C_OBJECT);
    if (!p) return;
    if (!gen) add_prop(J, p, J->a_constructor, jv_fromobj(o), PF_DONTENUM);
    add_prop(J, o, J->a_prototype, jv_fromobj(p), PF_DONTDEL | PF_DONTENUM);
}
static int arr_set(JS *J, jobj *o, uint32_t i, jv v) {
    if (i < o->ecount) { o->el[i] = v; }
    else if (i <= o->ecount + 1024u || i < o->ecount * 2u) {
        if (i + 1 > o->ecap) {
            uint32_t nc = o->ecap ? o->ecap : 4; while (nc < i + 1) nc *= 2;
            jv *ne = jrealloc(J, o->el, (size_t)o->ecap * 8, (size_t)nc * 8);
            if (!ne) return 0;
            o->el = ne; o->ecap = nc;
        }
        for (uint32_t k = o->ecount; k < i; k++) o->el[k] = JV_HOLE;
        o->el[i] = v; o->ecount = i + 1;
    } else return 2;
    if (i >= o->alen) o->alen = i + 1;
    return 1;
}
void js_del_prop(JS *J, jobj *o, prop *p) { del_prop(J, o, p); }
int js_array_set_length(JS *J, jobj *o, uint32_t n) {
    uint32_t stop = n;
    if (n < o->ecount) o->ecount = n;
    for (uint32_t i = 0; i < o->np; i++) {
        uint32_t ix;
        if ((o->props[i].flags & PF_DONTDEL) && js_str_index(o->props[i].key, &ix) && ix >= stop) stop = ix + 1;
    }
    for (uint32_t i = 0; i < o->np;) {
        uint32_t ix;
        if (js_str_index(o->props[i].key, &ix) && ix >= stop) del_prop(J, o, &o->props[i]); else i++;
    }
    o->alen = stop; return stop == n;
}
void js_make_slow(JS *J, jobj *a) {
    if (a->oflags & OF_SLOW) return;
    a->oflags |= OF_SLOW;
    if (a->cls != C_ARRAY) return;
    for (uint32_t i = 0; i < a->ecount; i++) if (a->el[i] != JV_HOLE) add_prop(J, a, js_str_from_index(J, i), a->el[i], 0);
    a->ecount = 0;
}
jobj *js_accessor_pair(JS *J, jv get, jv set) {
    jobj *p = js_obj_new(J, 0, C_ACC);
    if (!p) return 0;
    p->el = jalloc(J, 2 * sizeof(jv));
    if (!p->el) return 0;
    p->el[0] = get; p->el[1] = set; p->ecount = p->ecap = 2;
    return p;
}
int js_define_accessor(JS *J, jobj *o, jstr *key, jv fn, int is_set, uint8_t flags) {
    if (o->cls == C_ARRAY) js_make_slow(J, o);
    prop *p = js_find_own(o, key);
    if (p && (p->flags & PF_ACCESSOR)) { jv_obj(p->val)->el[is_set] = fn; p->flags = (uint8_t)(flags | PF_ACCESSOR); return 0; }
    jobj *pair = js_accessor_pair(J, is_set ? JV_UNDEF : fn, is_set ? fn : JV_UNDEF);
    if (!pair) return js_throw(J, -1, "out of memory");
    return js_define(J, o, key, jv_fromobj(pair), (uint8_t)(flags | PF_ACCESSOR));
}
static jstr *char_str(JS *J, uint16_t c) { uint16_t b[1] = { c }; return js_intern(J, js_str_new(J, b, 1)); }

jstr *js_symbol_new(JS *J, jstr *desc) {
    jstr *r = jalloc(J, sizeof(jstr) + (desc ? (size_t)desc->len * 2 : 0));
    if (!r) return 0;
    link_gc(J, &r->h, K_STR);
    static uint32_t serial = 0x9E3779B9u;
    r->len = desc ? desc->len : 0; if (r->len) memcpy(r->s, desc->s, (size_t)r->len * 2);
    r->hash = (serial += 0x61C88647u) | 1; r->h.flags = SF_SYMBOL | SF_INTERN;
    return r;
}
static int get_own(JS *J, jobj *o, jstr *key, jv *out, uint8_t *fl) {
    uint32_t ix;
    if (o->cls == C_ARRAY) {
        if (key == J->a_length) { *out = jv_num(o->alen); if (fl) *fl = (uint8_t)(PF_DONTENUM | PF_DONTDEL | ((o->oflags & OF_LENRO) ? PF_RO : 0)); return 1; }
        if (js_str_index(key, &ix) && ix < o->ecount && o->el[ix] != JV_HOLE) { *out = o->el[ix]; if (fl) *fl = 0; return 1; }
    } else if (o->cls == C_STRING && jv_isstr(o->prim)) {
        jstr *s = jv_str(o->prim);
        if (key == J->a_length) { *out = jv_num(s->len); if (fl) *fl = PF_RO | PF_DONTENUM | PF_DONTDEL; return 1; }
        if (js_str_index(key, &ix) && ix < s->len) { *out = jv_fromstr(char_str(J, s->s[ix])); if (fl) *fl = PF_RO | PF_DONTDEL; return 1; }
    } else if (o->cls == C_FUNCTION) ensure_func_proto(J, o);
    prop *p = js_find_own(o, key);
    if (!p) return 0;
    *out = p->val; if (fl) *fl = p->flags; return 1;
}
int js_get_own_flags(JS *J, jobj *o, jstr *key, uint8_t *fl) {
    jv t; uint8_t f = 0;
    if (o->host && o->host->has && o->host->has(J, o, key) > 0) { if (fl) *fl = 0; return 1; }
    if (!get_own(J, o, key, &t, &f)) return 0;
    if (fl) *fl = f;
    return 1;
}
int js_get_own(JS *J, jobj *o, jstr *key, jv *out, uint8_t *fl) { return get_own(J, o, key, out, fl); }
jstr *js_private_key(JS *J, jstr *name) {
    for (jstr *k = J->privates; k; k = k->inext) if (k->len == name->len && !memcmp(k->s, name->s, (size_t)k->len * 2)) return k;
    jstr *k = js_symbol_new(J, name); if (!k) return 0;
    k->h.flags |= SF_PRIVATE | SF_PERM; k->inext = J->privates; J->privates = k; return k;
}
static prop *private_find(JS *J, jobj *o, jstr *key) {
    for (jobj *c = o; c; c = c->proto) { prop *p = js_find_own(c, key); if (p) return p; }
    js_throw(J, 4, "Object has no such private member"); return 0;
}
int js_get_recv(JS *J, jobj *o, jstr *key, jv recv, jv *out) {
    if (key->h.flags & SF_PRIVATE) {
        prop *p = private_find(J, o, key); if (!p) return 1;
        if (!(p->flags & PF_ACCESSOR)) { *out = p->val; return 0; }
        jv g = jv_obj(p->val)->el[0]; if (!js_typeof_is_callable(g)) return js_throw(J, 4, "Private member has no getter");
        return js_call(J, g, recv, 0, 0, out);
    }
    for (jobj *c = o; c; c = c->proto) {
        if (c->host && c->host->get) {
            int r = c->host->get(J, c, key, out);
            if (r < 0) return 1;
            if (r > 0) return 0;
        }
        uint8_t fl = 0;
        if (get_own(J, c, key, out, &fl)) {
            if (fl & PF_ACCESSOR) {
                jv g = jv_obj(*out)->el[0];
                *out = JV_UNDEF;
                return js_typeof_is_callable(g) ? js_call(J, g, recv, 0, 0, out) : 0;
            }
            return 0;
        }
    }
    *out = JV_UNDEF; return 0;
}
int js_get(JS *J, jobj *o, jstr *key, jv *out) { return js_get_recv(J, o, key, jv_fromobj(o), out); }
int js_get_index(JS *J, jobj *o, uint32_t i, jv *out) {
    if (o->cls == C_ARRAY && i < o->ecount && o->el[i] != JV_HOLE) { *out = o->el[i]; return 0; }
    return js_get(J, o, js_str_from_index(J, i), out);
}
int js_has(JS *J, jobj *o, jstr *key) {
    jv t;
    for (jobj *c = o; c; c = c->proto) {
        if (c->host && c->host->has) { int r = c->host->has(J, c, key); if (r > 0) return 1; }
        if (get_own(J, c, key, &t, 0)) return 1;
    }
    return 0;
}
static int cant(JS *J, jstr *key, const char *why, int thr) {
    if (!thr) return 0;
    char b[96]; uint32_t n = js_str_to_utf8(key, b, sizeof b - 1); b[n < sizeof b - 1 ? n : sizeof b - 1] = 0;
    return js_throw(J, 4, "Cannot %s property '%s'", why, b);
}
int js_put_ex(JS *J, jobj *o, jstr *key, jv v, int thr) {
    jv t; uint8_t fl = 0; uint32_t ix; int own;
    if (key->h.flags & SF_PRIVATE) {
        prop *p = private_find(J, o, key); if (!p) return 1;
        if (p->flags & PF_ACCESSOR) { jv set = jv_obj(p->val)->el[1], r; if (!js_typeof_is_callable(set)) return js_throw(J, 4, "Private member has no setter"); return js_call(J, set, jv_fromobj(o), 1, &v, &r); }
        if (p != js_find_own(o, key) || (js_typeof_is_callable(p->val) && (p->flags & PF_CONST))) return js_throw(J, 4, "Private method is not writable");
        p->val = v; return 0;
    }
    if (o->host && o->host->put) { int r = o->host->put(J, o, key, v); if (r < 0) return 1; if (r > 0) return 0; }
    if (o->cls != C_ARRAY && o->cls != C_STRING && (o->cls != C_FUNCTION || key != J->a_prototype)) {
        prop *q = js_find_own(o, key);
        if (q && !(q->flags & (PF_ACCESSOR | PF_RO))) { q->val = v; return 0; }
    }
    own = get_own(J, o, key, &t, &fl);
    if (!own) for (jobj *c = o->proto; c; c = c->proto) if (get_own(J, c, key, &t, &fl)) break;
    if (fl & PF_ACCESSOR) {
        jv set = jv_obj(t)->el[1], r;
        if (!js_typeof_is_callable(set)) return cant(J, key, "set getter-only", thr);
        return js_call(J, set, jv_fromobj(o), 1, &v, &r);
    }
    if (fl & PF_RO) return cant(J, key, "assign to read only", thr);
    if (!own && (o->oflags & OF_NOEXT)) return cant(J, key, "add", thr);
    if (o->cls == C_ARRAY) {
        if (key == J->a_length) {
            double d; if (js_to_number(J, v, &d)) return 1;
            uint32_t n = d >= 0 && d <= 4294967295.0 ? (uint32_t)d : 0;
            if (d != (double)n) return js_throw(J, 1, "Invalid array length");
            if (!js_array_set_length(J, o, n)) return cant(J, key, "shrink", thr);
            return 0;
        }
        if (js_str_index(key, &ix)) {
            if (ix >= o->alen && (o->oflags & OF_LENRO)) return cant(J, key, "add", thr);
            if (!(o->oflags & OF_SLOW)) {
                int r = arr_set(J, o, ix, v); if (r == 1) return 0; if (!r) return js_throw(J, -1, "out of memory");
            }
            if (ix >= o->alen) o->alen = ix + 1;
        }
    }
    prop *p = js_find_own(o, key);
    if (p) { p->val = v; return 0; }
    if (!add_prop(J, o, key, v, 0)) return js_throw(J, -1, "out of memory");
    return 0;
}
int js_put(JS *J, jobj *o, jstr *key, jv v) { return js_put_ex(J, o, key, v, 1); }
int js_put_index(JS *J, jobj *o, uint32_t i, jv v) {
    if (o->cls == C_ARRAY && !o->host && !o->oflags) { int r = arr_set(J, o, i, v); if (r == 1) return 0; }
    return js_put(J, o, js_str_from_index(J, i), v);
}
int js_add_fresh(JS *J, jobj *o, jstr *key, jv v, uint8_t flags) { return add_prop(J, o, key, v, flags) ? 0 : js_throw(J, -1, "out of memory"); }
int js_define(JS *J, jobj *o, jstr *key, jv v, uint8_t flags) {
    prop *p = js_find_own(o, key);
    if (p) { p->val = v; p->flags = flags; return 0; }
    return add_prop(J, o, key, v, flags) ? 0 : js_throw(J, -1, "out of memory");
}
int js_define_cstr(JS *J, jobj *o, const char *name, jv v, uint8_t flags) {
    return js_define(J, o, js_intern_cstr(J, name), v, flags);
}
int js_delete(JS *J, jobj *o, jstr *key, int *ok) {
    uint32_t ix; *ok = 1;
    if (o->host && o->host->del) { int r = o->host->del(J, o, key); if (r < 0) return 1; if (r > 0) { *ok = 1; return 0; } }
    if (o->cls == C_ARRAY) {
        if (key == J->a_length) { *ok = 0; return 0; }
        if (js_str_index(key, &ix) && ix < o->ecount) { o->el[ix] = JV_HOLE; return 0; }
    } else if (o->cls == C_STRING && jv_isstr(o->prim)) {
        if (key == J->a_length || (js_str_index(key, &ix) && ix < jv_str(o->prim)->len)) { *ok = 0; return 0; }
    }
    prop *p = js_find_own(o, key);
    if (!p) return 0;
    if (p->flags & PF_DONTDEL) { *ok = 0; return 0; }
    del_prop(J, o, p);
    return 0;
}
jobj *js_array_new(JS *J, uint32_t len) {
    jobj *a = js_obj_new(J, J->arrproto, C_ARRAY);
    if (a) a->alen = len;
    return a;
}
jobj *js_func_native(JS *J, const char *name, jnative fn, uint32_t nargs) {
    jobj *f = js_obj_new(J, J->funcproto, C_FUNCTION);
    if (!f) return 0;
    f->native = fn; f->nargs = nargs;
    add_prop(J, f, J->a_length, jv_num(nargs), PF_RO | PF_DONTENUM);
    if (name) add_prop(J, f, J->a_name, jv_fromstr(js_intern_cstr(J, name)), PF_RO | PF_DONTENUM);
    return f;
}
jobj *js_define_native(JS *J, jobj *o, const char *name, jnative fn, uint32_t nargs) {
    jobj *f = js_func_native(J, name, fn, nargs);
    if (f) js_define_cstr(J, o, name, jv_fromobj(f), PF_DONTENUM);
    return f;
}

void js_push(JS *J, jv v) { if (J->sp < J->stack_end) *J->sp++ = v; }
void js_pop(JS *J, int n) { J->sp -= n; }

int js_throw(JS *J, int errtype, const char *fmt, ...) {
    char buf[200]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    static int log = -1; if (log < 0) log = getenv("PARALLAX_THROWLOG") != 0;
    if (log) {
        char at[121] = ""; jobj *f = J->fenv ? (jobj *)J->fenv->hdata : 0;
        if (f && f->code && f->code->src && f->code->pos < f->code->src->len) { uint32_t i = 0; for (uint32_t k = f->code->pos; k < f->code->src->len && i < 120; k++) { uint16_t c = f->code->src->s[k]; at[i++] = c >= 32 && c < 127 ? (char)c : ' '; } at[i] = 0; }
        fprintf(stderr, "[throw] %s  @ %s\n", buf, at);
    }
    jobj *proto = errtype >= 0 && errtype < 6 ? J->errproto_t[errtype] : J->errproto;
    jobj *e = js_obj_new(J, proto, C_ERROR);
    if (e) add_prop(J, e, J->a_message, jv_fromstr(js_str_utf8(J, buf, (uint32_t)strlen(buf))), PF_DONTENUM);
    J->exc = e ? jv_fromobj(e) : JV_UNDEF;
    return 1;
}

int js_to_boolean(jv v) {
    switch (JV_TAGOF(v)) {
    case JT_NUM: { double d = jv_dbl(v); return d == d && d != 0; }
    case JT_BOOL: return JV_PAY(v) != 0;
    case JT_STR: return jv_str(v)->len != 0;
    case JT_SYM: return !(jv_str(v)->h.flags & SF_BIG) || jv_str(v)->len != 0;
    case JT_OBJ: return 1;
    default: return 0;
    }
}
int js_to_primitive(JS *J, jv v, int hint, jv *out) {
    if (!jv_isobj(v)) { *out = v; return 0; }
    jobj *o = jv_obj(v);
    if (!hint) hint = o->cls == C_DATE ? 2 : 1;
    jstr *order[2] = { hint == 2 ? J->a_toString : J->a_valueOf, hint == 2 ? J->a_valueOf : J->a_toString };
    for (int i = 0; i < 2; i++) {
        jv f;
        if (js_get(J, o, order[i], &f)) return 1;
        if (jv_isobj(f) && js_typeof_is_callable(f)) {
            jv r;
            js_push(J, v);
            int e = js_call(J, f, v, 0, 0, &r);
            js_pop(J, 1);
            if (e) return 1;
            if (!jv_isobj(r)) { *out = r; return 0; }
        }
    }
    return js_throw(J, 4, "Cannot convert object to primitive value");
}
double js_str_to_num(const jstr *s) {
    uint32_t a = 0, b = s->len;
    #define WS(c) ((c) == 9 || (c) == 10 || (c) == 11 || (c) == 12 || (c) == 13 || (c) == 32 || (c) == 0xA0 || (c) == 0x2028 || (c) == 0x2029 || (c) == 0xFEFF || (c) == 0x1680 || ((c) >= 0x2000 && (c) <= 0x200A) || (c) == 0x202F || (c) == 0x205F || (c) == 0x3000)
    while (a < b && WS(s->s[a])) a++;
    while (b > a && WS(s->s[b - 1])) b--;
    if (a == b) return 0;
    char buf[400]; uint32_t n = b - a;
    if (n >= sizeof buf) n = sizeof buf - 1;
    for (uint32_t i = 0; i < n; i++) { uint16_t c = s->s[a + i]; if (c > 127) return NAN; buf[i] = (char)c; }
    buf[n] = 0;
    char *p = buf; int neg = 0;
    if (n > 2 && buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X')) {
        double v = 0;
        for (p = buf + 2; *p; p++) {
            int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
            if (d < 0) return NAN;
            v = v * 16 + d;
        }
        return v;
    }
    if (*p == '+' || *p == '-') { neg = *p == '-'; p++; }
    if (!strcmp(p, "Infinity")) return neg ? -INFINITY : INFINITY;
    const char *q = p; int digs = 0;
    while (*q >= '0' && *q <= '9') { q++; digs++; }
    if (*q == '.') { q++; while (*q >= '0' && *q <= '9') { q++; digs++; } }
    if (!digs) return NAN;
    if (*q == 'e' || *q == 'E') { q++; if (*q == '+' || *q == '-') q++; if (!(*q >= '0' && *q <= '9')) return NAN; while (*q >= '0' && *q <= '9') q++; }
    if (*q) return NAN;
    double v = strtod(p, 0);
    return neg ? -v : v;
}
int js_to_number(JS *J, jv v, double *out) {
    switch (JV_TAGOF(v)) {
    case JT_NUM: *out = jv_dbl(v); return 0;
    case JT_UNDEF: *out = NAN; return 0;
    case JT_NULL: *out = 0; return 0;
    case JT_BOOL: *out = JV_PAY(v) ? 1 : 0; return 0;
    case JT_STR: *out = js_str_to_num(jv_str(v)); return 0;
    case JT_SYM: return js_throw(J, 4, js_is_big(v) ? "Cannot convert a BigInt value to a number" : "Cannot convert a Symbol value to a number");
    case JT_OBJ: { jv p; if (js_to_primitive(J, v, 1, &p)) return 1; return js_to_number(J, p, out); }
    default: *out = NAN; return 0;
    }
}
jstr *js_num_to_str(JS *J, double d) {
    if (d != d) return J->a_NaN;
    if (d == 0) return J->digits[0];
    if (isinf(d)) return js_intern_cstr(J, d < 0 ? "-Infinity" : "Infinity");
    if (d >= 0 && d < 10 && d == (double)(int)d) return J->digits[(int)d];
    char out[64]; int neg = d < 0; if (neg) d = -d;
    if (d < 9007199254740992.0 && d == (double)(uint64_t)d) {
        uint64_t u = (uint64_t)d; char t[24]; int n = 0, o = 0;
        while (u) { t[n++] = (char)('0' + u % 10); u /= 10; }
        if (neg) out[o++] = '-';
        while (n) out[o++] = t[--n];
        out[o] = 0;
        return js_intern_cstr(J, out);
    }
    char e[40]; int k = 0, exp10 = 0;
    for (int prec = d < 2.3e-308 ? 1 : 15; prec <= 17; prec++) {
        snprintf(e, sizeof e, "%.*e", prec - 1, d);
        if (strtod(e, 0) == d || prec == 17) {
            char *x = strchr(e, 'e'); exp10 = atoi(x + 1);
            char dig[24]; int dn = 0;
            for (char *c = e; c < x; c++) if (*c >= '0' && *c <= '9') dig[dn++] = *c;
            while (dn > 1 && dig[dn - 1] == '0') dn--;
            k = dn; memcpy(e, dig, (size_t)dn); e[dn] = 0; break;
        }
    }
    int n = exp10 + 1, o = 0;
    if (neg) out[o++] = '-';
    if (k <= n && n <= 21) { memcpy(out + o, e, (size_t)k); o += k; for (int i = 0; i < n - k; i++) out[o++] = '0'; }
    else if (0 < n && n <= 21) { memcpy(out + o, e, (size_t)n); o += n; out[o++] = '.'; memcpy(out + o, e + n, (size_t)(k - n)); o += k - n; }
    else if (-6 < n && n <= 0) { out[o++] = '0'; out[o++] = '.'; for (int i = 0; i < -n; i++) out[o++] = '0'; memcpy(out + o, e, (size_t)k); o += k; }
    else {
        out[o++] = e[0];
        if (k > 1) { out[o++] = '.'; memcpy(out + o, e + 1, (size_t)(k - 1)); o += k - 1; }
        o += snprintf(out + o, 16, "e%c%d", n - 1 < 0 ? '-' : '+', abs(n - 1));
    }
    out[o] = 0;
    return js_intern_cstr(J, out);
}
int js_to_string(JS *J, jv v, jstr **out) {
    switch (JV_TAGOF(v)) {
    case JT_NUM: *out = js_num_to_str(J, jv_dbl(v)); return 0;
    case JT_UNDEF: *out = J->a_undefined; return 0;
    case JT_NULL: *out = J->a_null; return 0;
    case JT_BOOL: *out = JV_PAY(v) ? J->a_true : J->a_false; return 0;
    case JT_STR: *out = jv_str(v); return 0;
    case JT_SYM: if (js_is_big(v)) { *out = js_big_to_string(J, v, 10); return *out ? 0 : js_throw(J, -1, "out of memory"); } return js_throw(J, 4, "Cannot convert a Symbol value to a string");
    case JT_OBJ: { jv p; if (js_to_primitive(J, v, 2, &p)) return 1; return js_to_string(J, p, out); }
    default: *out = J->a_undefined; return 0;
    }
}
int js_to_object(JS *J, jv v, jobj **out) {
    jobj *o;
    switch (JV_TAGOF(v)) {
    case JT_OBJ: *out = jv_obj(v); return 0;
    case JT_UNDEF: case JT_NULL: return js_throw(J, 4, "Cannot convert undefined or null to object");
    case JT_BOOL: o = js_obj_new(J, J->boolproto, C_BOOLEAN); break;
    case JT_STR: o = js_obj_new(J, J->strproto, C_STRING); break;
    case JT_SYM: o = js_obj_new(J, js_is_big(v) ? J->bigproto : J->symproto, C_SYMBOL); break;
    default: o = js_obj_new(J, J->numproto, C_NUMBER); break;
    }
    if (!o) return js_throw(J, -1, "out of memory");
    o->prim = v; *out = o; return 0;
}
int js_typeof_is_callable(jv v) { return jv_isobj(v) && jv_obj(v)->cls == C_FUNCTION; }

int js_strict_equals(jv a, jv b) {
    int ta = JV_TAGOF(a), tb = JV_TAGOF(b);
    if (ta != tb) return 0;
    switch (ta) {
    case JT_NUM: return jv_dbl(a) == jv_dbl(b);
    case JT_STR: { jstr *x = jv_str(a), *y = jv_str(b); return x == y || (x->len == y->len && !memcmp(x->s, y->s, (size_t)x->len * 2)); }
    case JT_OBJ: case JT_BOOL: case JT_SYM: return a == b;
    default: return 1;
    }
}
int js_loose_equals(JS *J, jv a, jv b, int *res) {
    int ta = JV_TAGOF(a), tb = JV_TAGOF(b);
    if (ta == tb) { *res = js_strict_equals(a, b); return 0; }
    if ((js_is_big(a) && tb != JT_OBJ && tb != JT_UNDEF && tb != JT_NULL) || (js_is_big(b) && ta != JT_OBJ && ta != JT_UNDEF && ta != JT_NULL)) return js_big_loose_eq(J, a, b, res);
    if ((ta == JT_UNDEF || ta == JT_NULL) && (tb == JT_UNDEF || tb == JT_NULL)) { *res = 1; return 0; }
    if (ta == JT_UNDEF || ta == JT_NULL || tb == JT_UNDEF || tb == JT_NULL) { *res = 0; return 0; }
    if ((ta == JT_NUM && tb == JT_STR) || (ta == JT_STR && tb == JT_NUM) || ta == JT_BOOL || tb == JT_BOOL) {
        double x, y;
        if (js_to_number(J, a, &x) || js_to_number(J, b, &y)) return 1;
        *res = x == y; return 0;
    }
    if (ta == JT_OBJ || tb == JT_OBJ) {
        jv pa = a, pb = b;
        if (ta == JT_OBJ && js_to_primitive(J, a, 0, &pa)) return 1;
        if (tb == JT_OBJ && js_to_primitive(J, b, 0, &pb)) return 1;
        return js_loose_equals(J, pa, pb, res);
    }
    *res = 0; return 0;
}

static void free_internal(JS *J, jobj *o) {
    if (o->cls == C_GENERATOR) co_free(o->hdata);
    else if (o->cls == C_MAP || o->cls == C_SET || o->cls == C_WEAKMAP || o->cls == C_WEAKSET || o->cls == C_BUFFER) { extern void js_es6_free(JS *J, jobj *o); js_es6_free(J, o); }
}
static vec g_markstack_dummy;
typedef struct { gch **v; uint32_t n, cap; } gcstack;
static gcstack *g_gs;
static void gs_push(gch *g) {
    if (!g || g->mark) return;
    g->mark = 1;
    if (g->kind == K_STR) return;
    if (g->kind == K_ROPE) { jrope *r = (jrope *)g; if (r->flat) r->flat->h.mark = 1; return; }
    if (g_gs->n == g_gs->cap) { g_gs->cap = g_gs->cap ? g_gs->cap * 2 : 1024; g_gs->v = realloc(g_gs->v, g_gs->cap * sizeof(gch *)); }
    g_gs->v[g_gs->n++] = g;
}
void js_gc_mark(JS *J, jv v) { (void)J; int t = JV_TAGOF(v); if (t == JT_STR || t == JT_OBJ || t == JT_SYM) gs_push((gch *)(uintptr_t)JV_PAY(v)); }
static void mark_obj(JS *J, jobj *o) {
    if (o->proto) gs_push(&o->proto->h);
    if (o->scope) gs_push(&o->scope->h);
    for (uint32_t i = 0; i < o->np; i++) { gs_push(&o->props[i].key->h); js_gc_mark(J, o->props[i].val); }
    js_gc_mark(J, o->prim);
    for (uint32_t i = 0; i < o->ecount; i++) js_gc_mark(J, o->el[i]);
    if (o->cls == C_ACT && o->hdata) gs_push(&((jobj *)o->hdata)->h);
    else if (o->cls == C_GENERATOR && o->hdata) co_mark(J, o->hdata);
}
void js_gc(JS *J) {
    gcstack gs = {0}; g_gs = &gs; (void)g_markstack_dummy;
    gs_push(&J->global->h); if (J->scope) gs_push(&J->scope->h);
    jobj *protos[] = { J->objproto, J->funcproto, J->arrproto, J->strproto, J->numproto, J->boolproto, J->dateproto, J->regproto, J->errproto, J->ctor_array, J->ctor_regexp, J->thrower };
    for (size_t i = 0; i < sizeof protos / sizeof *protos; i++) if (protos[i]) gs_push(&protos[i]->h);
    for (int i = 0; i < 6; i++) if (J->errproto_t[i]) gs_push(&J->errproto_t[i]->h);
    for (jv *p = J->stack; p < J->sp; p++) js_gc_mark(J, *p);
    js_gc_mark(J, J->exc); js_gc_mark(J, J->retval); js_gc_mark(J, J->compl_v); js_gc_mark(J, J->this_v);
    js_gc_mark(J, J->new_target); js_gc_mark(J, J->callee);
    jobj *more[] = { J->fenv, J->jobs, J->keep, J->symproto, J->iterproto, J->arriterproto, J->striterproto, J->genproto, J->asyncgenproto, J->promiseproto, J->promise_ctor, J->arr_values_fn, J->bigproto };
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) if (more[i]) gs_push(&more[i]->h);
    js_mark_ctxs(J);
    for (int i = 0; i < J->npool; i++) gs_push(&J->pool[i]->h);
    if (J->label) gs_push(&J->label->h);
    if (J->mark_hook) J->mark_hook(J);
    while (gs.n) { gch *g = gs.v[--gs.n]; mark_obj(J, (jobj *)g); }
    free(gs.v); g_gs = 0;
    for (uint32_t b = 0; b < J->icap; b++) {
        jstr **pp = &J->itab[b];
        while (*pp) { jstr *s = *pp; if (!s->h.mark && !(s->h.flags & SF_PERM)) { *pp = s->inext; J->icount--; } else pp = &s->inext; }
    }
    gch **pp = &J->all; size_t live = 0;
    while (*pp) {
        gch *g = *pp;
        if (g->mark || (g->kind == K_STR && (g->flags & SF_PERM))) {
            g->mark = 0;
            live += g->kind == K_STR ? sizeof(jstr) + ((jstr *)g)->len * 2 : g->kind == K_ROPE ? sizeof(jrope) + ((jrope *)g)->len * 2 : sizeof(jobj);
            pp = &g->next;
        } else {
            *pp = g->next;
            if (g->kind == K_STR) jfree(J, g, sizeof(jstr) + (size_t)((jstr *)g)->len * 2);
            else if (g->kind == K_ROPE) rope_release(J, (jrope *)g);
            else {
                jobj *o = (jobj *)g;
                if (o->host && J->finalize_hook) J->finalize_hook(J, o);
                if (o->hdata && !o->host) free_internal(J, o);
                if (o->props) jfree(J, o->props, (size_t)o->cap * sizeof(prop));
                if (o->hidx) jfree(J, o->hidx, (size_t)o->hcap * 4);
                if (o->el) jfree(J, o->el, (size_t)o->ecap * 8);
                extern void js_regexp_release(JS *J, jobj *o);
                if (o->re) js_regexp_release(J, o);
                jfree(J, o, sizeof(jobj));
            }
        }
    }
    J->gc_runs++;
    J->gc_threshold = J->gc_stress ? 0 : (J->heap_bytes * 2 > JS_GC_MIN ? J->heap_bytes * 2 : JS_GC_MIN);
    (void)live; J->gc_pressure = 0;
}
#define MEM_RESERVE (8u << 20)
int js_memory_short(JS *J, size_t need) {
    if (plat_mem_available() >= MEM_RESERVE + need) return 0;
    js_gc(J);
    return plat_mem_available() < MEM_RESERVE + need;
}
void js_gc_safepoint(JS *J) {
    if (J->heap_bytes + J->gc_pressure > J->gc_threshold) js_gc(J);
    if (J->heap_bytes < J->mem_next) return;
    J->mem_next = J->heap_bytes + (1u << 20);
    if (plat_mem_available() >= MEM_RESERVE) return;
    js_gc(J);
    if (plat_mem_available() < MEM_RESERVE && J->ops_limit) { J->no_memory = 1; J->ops = J->ops_limit; J->mem_next = 0; }
}

JS *js_new(void) {
    JS *J = calloc(1, sizeof(JS));
    if (!J) return 0;
    J->gc_threshold = JS_GC_MIN;
    size_t n = (1u << 16) + 4096;
    J->stack = mem_region(MEM_JS, n * sizeof(jv));
    if (!J->stack) { free(J); return 0; }
    J->sp = J->stack; J->stack_end = J->stack + n - 64; J->main_stack = J->stack; J->main_stack_len = n;
    arena_init(&J->ast, MEM_JS, 64 * 1024);
    J->exc = J->retval = J->this_v = J->compl_v = JV_UNDEF;
    #define ATOM(f, s) do { J->f = js_intern_cstr(J, s); J->f->h.flags |= SF_PERM; } while (0)
    ATOM(a_length, "length"); ATOM(a_prototype, "prototype"); ATOM(a_constructor, "constructor"); ATOM(a_arguments, "arguments");
    ATOM(a_callee, "callee"); ATOM(a_name, "name"); ATOM(a_message, "message"); ATOM(a_toString, "toString"); ATOM(a_valueOf, "valueOf");
    ATOM(a_index, "index"); ATOM(a_input, "input"); ATOM(a_lastIndex, "lastIndex"); ATOM(a_empty, ""); ATOM(a_undefined, "undefined");
    ATOM(a_null, "null"); ATOM(a_true, "true"); ATOM(a_false, "false"); ATOM(a_NaN, "NaN"); ATOM(a_Infinity, "Infinity");
    ATOM(a_object, "object"); ATOM(a_function, "function"); ATOM(a_number, "number"); ATOM(a_string, "string");
    ATOM(a_next, "next"); ATOM(a_done, "done"); ATOM(a_value, "value"); ATOM(a_then, "then"); ATOM(a_return, "return");
    J->new_target = J->callee = JV_UNDEF;
    ATOM(a_boolean, "boolean"); ATOM(a_source, "source"); ATOM(a_global, "global"); ATOM(a_ignoreCase, "ignoreCase"); ATOM(a_multiline, "multiline");
    for (int i = 0; i < 10; i++) { char b[2] = { (char)('0' + i), 0 }; J->digits[i] = js_intern_cstr(J, b); J->digits[i]->h.flags |= SF_PERM; }
    J->objproto = js_obj_new(J, 0, C_OBJECT);
    J->funcproto = js_obj_new(J, J->objproto, C_FUNCTION);
    J->global = js_obj_new(J, J->objproto, C_OBJECT);
    J->scope = J->global;
    J->keep = js_obj_new(J, 0, C_OBJECT);
    js_init_builtins(J);
    js_init_regexp(J);
    js_init_date(J);
    js_init_es5(J);
    js_init_es6(J);
    return J;
}
void js_free(JS *J) {
    if (!J) return;
    J->global = 0; J->scope = 0;
    js_jit_free(J);
    { extern void js_modules_free(JS *J); js_modules_free(J); }
    for (gch *g = J->all, *n; g; g = n) {
        n = g->next;
        if (g->kind == K_ROPE) { rope_release(J, (jrope *)g); continue; }
        if (g->kind == K_OBJ) {
            jobj *o = (jobj *)g;
            if (o->host && J->finalize_hook) J->finalize_hook(J, o);
            if (o->hdata && !o->host) free_internal(J, o);
            free(o->props); free(o->hidx); free(o->el);
            extern void js_regexp_release(JS *J, jobj *o);
            if (o->re) js_regexp_release(J, o);
        }
        free(g);
    }
    mem_track(MEM_JS, -(ptrdiff_t)J->heap_bytes);
    free(J->itab); arena_free(&J->ast);
    mem_region_free(MEM_JS, J->main_stack, J->main_stack_len * sizeof(jv));
    free(J);
}
size_t js_heap_bytes(const JS *J) { return J->heap_bytes; }
size_t js_ast_bytes(const JS *J) { size_t n = 0; for (const arena_chunk *c = J->ast.head; c; c = c->next) n += c->size; return n; }
int js_to_cstr(JS *J, jv v, char *buf, uint32_t cap) {
    jstr *s; if (js_to_string(J, v, &s)) return 0;
    uint32_t n = js_str_to_utf8(s, buf, cap ? cap - 1 : 0);
    if (cap) buf[n < cap ? n : cap - 1] = 0;
    return 1;
}
int js_exc_text(JS *J, char *buf, uint32_t cap) {
    jv v = J->exc;
    if (jv_isobj(v) && jv_obj(v)->cls == C_ERROR) {
        jv n, m; jstr *ns = J->a_empty, *ms = J->a_empty;
        if (!js_get(J, jv_obj(v), J->a_name, &n) && jv_isstr(n)) ns = jv_str(n);
        if (!js_get(J, jv_obj(v), J->a_message, &m) && jv_isstr(m)) ms = jv_str(m);
        char a[120], b[160];
        uint32_t al = js_str_to_utf8(ns, a, sizeof a - 1), bl = js_str_to_utf8(ms, b, sizeof b - 1);
        a[al < sizeof a - 1 ? al : sizeof a - 1] = 0; b[bl < sizeof b - 1 ? bl : sizeof b - 1] = 0;
        snprintf(buf, cap, "%s: %s", a, b); return 1;
    }
    return js_to_cstr(J, v, buf, cap);
}
