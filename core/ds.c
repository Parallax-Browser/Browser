#include "ds.h"
#include <string.h>

void vec_init(vec *v, uint8_t tag) { v->data = 0; v->len = v->cap = 0; v->tag = tag; }
void *vec_push(vec *v, uint32_t esz) {
    if (v->len == v->cap) {
        uint32_t nc = v->cap ? v->cap * 2 : 8;
        if (nc < v->cap || nc > UINT32_MAX / esz) return 0;
        uint8_t *nd = mem_region(v->tag, (size_t)nc * esz);
        if (!nd) return 0;
        if (v->data) { memcpy(nd, v->data, (size_t)v->len * esz);
            mem_region_free(v->tag, v->data, (size_t)v->cap * esz); }
        v->data = nd; v->cap = nc;
    }
    return v->data + (size_t)v->len++ * esz;
}
void *vec_at(const vec *v, uint32_t esz, uint32_t i) { return i < v->len ? v->data + (size_t)i * esz : 0; }
void vec_free(vec *v, uint32_t esz) {
    if (v->data) mem_region_free(v->tag, v->data, (size_t)v->cap * esz);
    v->data = 0; v->len = v->cap = 0;
}

void u32map_init(u32map *m, uint8_t tag) { m->slots = 0; m->cap = m->count = 0; m->tag = tag; }
static uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
static int map_grow(u32map *m) {
    uint32_t nc = m->cap ? m->cap * 2 : 16;
    if (nc < m->cap || nc > UINT32_MAX / 8u) return 0;
    uint32_t *ns = mem_region(m->tag, (size_t)nc * 8);
    if (!ns) return 0;
    for (uint32_t i = 0; i < m->cap; i++) {
        uint32_t k = m->slots[2 * i];
        if (!k) continue;
        uint32_t j = mix(k) & (nc - 1);
        while (ns[2 * j]) j = (j + 1) & (nc - 1);
        ns[2 * j] = k; ns[2 * j + 1] = m->slots[2 * i + 1];
    }
    if (m->slots) mem_region_free(m->tag, m->slots, (size_t)m->cap * 8);
    m->slots = ns; m->cap = nc; return 1;
}
int u32map_put(u32map *m, uint32_t key, uint32_t val) {
    if (!key) return 0;
    if (m->count >= UINT32_MAX - 1u) return 0;
    if ((m->count + 1u) * 4u > m->cap * 3u && !map_grow(m)) return 0;
    uint32_t j = mix(key) & (m->cap - 1);
    while (m->slots[2 * j] && m->slots[2 * j] != key) j = (j + 1) & (m->cap - 1);
    if (!m->slots[2 * j]) { m->slots[2 * j] = key; m->count++; }
    m->slots[2 * j + 1] = val; return 1;
}
int u32map_get(const u32map *m, uint32_t key, uint32_t *val) {
    if (!m->cap || !key) return 0;
    uint32_t j = mix(key) & (m->cap - 1);
    while (m->slots[2 * j]) {
        if (m->slots[2 * j] == key) { if (val) *val = m->slots[2 * j + 1]; return 1; }
        j = (j + 1) & (m->cap - 1);
    }
    return 0;
}
void u32map_free(u32map *m) {
    if (m->slots) mem_region_free(m->tag, m->slots, (size_t)m->cap * 8);
    m->slots = 0; m->cap = m->count = 0;
}

uint32_t hash_bytes(const char *s, uint32_t n) {
    uint32_t h = 2166136261u;
    while (n--) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h ? h : 1;
}
int atoms_init(atoms *t, uint8_t tag) {
    t->tag = tag; arena_init(&t->a, tag, 8192); vec_init(&t->entries, tag);
    t->tcap = 64; t->table = mem_region(tag, (size_t)t->tcap * 4);
    return t->table != 0;
}
static int atoms_rehash(atoms *t) {
    uint32_t nc = t->tcap * 2;
    if (nc < t->tcap || nc > UINT32_MAX / 4u) return 0;
    uint32_t *nt = mem_region(t->tag, (size_t)nc * 4);
    if (!nt) return 0;
    for (uint32_t i = 0; i < t->entries.len; i++) {
        const atom_entry *e = (atom_entry *)t->entries.data + i;
        uint32_t j = e->hash & (nc - 1);
        while (nt[j]) j = (j + 1) & (nc - 1);
        nt[j] = i + 1;
    }
    mem_region_free(t->tag, t->table, (size_t)t->tcap * 4);
    t->table = nt; t->tcap = nc; return 1;
}
uint32_t atom_intern(atoms *t, const char *s, uint32_t len) {
    uint32_t h = hash_bytes(s, len), j = h & (t->tcap - 1);
    while (t->table[j]) {
        const atom_entry *e = (atom_entry *)t->entries.data + (t->table[j] - 1);
        if (e->hash == h && e->len == len && !memcmp(e->str, s, len)) return t->table[j];
        j = (j + 1) & (t->tcap - 1);
    }
    if ((t->entries.len + 1) * 4 > t->tcap * 3) {
        if (!atoms_rehash(t)) return 0;
        j = h & (t->tcap - 1); while (t->table[j]) j = (j + 1) & (t->tcap - 1);
    }
    char *copy = arena_alloc(&t->a, (size_t)len + 1, 1);
    atom_entry *e = vec_push(&t->entries, sizeof(atom_entry));
    if (!copy || !e) return 0;
    memcpy(copy, s, len); copy[len] = 0;
    e->str = copy; e->len = len; e->hash = h;
    t->table[j] = t->entries.len;
    return t->entries.len;
}
const char *atom_str(const atoms *t, uint32_t id, uint32_t *len) {
    const atom_entry *e = vec_at(&t->entries, sizeof(atom_entry), id - 1);
    if (!id || !e) return 0;
    if (len) *len = e->len;
    return e->str;
}
uint32_t atoms_count(const atoms *t) { return t->entries.len; }
void atoms_free(atoms *t) {
    arena_free(&t->a); vec_free(&t->entries, sizeof(atom_entry));
    if (t->table) mem_region_free(t->tag, t->table, (size_t)t->tcap * 4);
    t->table = 0;
}

void bitset_init(bitset *b, uint8_t tag) {
    b->words = 0; b->nbits = b->cap_words = 0; b->tag = tag;
}
int bitset_resize(bitset *b, uint32_t nbits) {
    if (nbits == UINT32_MAX) return 0;
    uint32_t nw = ((uint64_t)nbits + 31u) >> 5;
    if (nw <= b->cap_words) {
        b->nbits = nbits;
        if (nw < b->cap_words) memset(b->words + nw, 0, (size_t)(b->cap_words - nw) * 4);
        return 1;
    }
    uint32_t nc = b->cap_words ? b->cap_words * 2 : 1;
    while (nc < nw) {
        if (nc > UINT32_MAX / 2u) return 0;
        nc *= 2;
    }
    if (nc < b->cap_words) return 0;
    uint32_t *nwdata = mem_region(b->tag, (size_t)nc * 4);
    if (!nwdata) return 0;
    if (b->words) {
        memcpy(nwdata, b->words, (size_t)b->cap_words * 4);
        mem_region_free(b->tag, b->words, (size_t)b->cap_words * 4);
    }
    b->words = nwdata; b->cap_words = nc; b->nbits = nbits;
    if (nw > 0) memset(b->words + nw, 0, (size_t)(nc - nw) * 4);
    return 1;
}
void bitset_set(bitset *b, uint32_t bit) {
    if (bit == UINT32_MAX) return;
    if (bit >= b->nbits && !bitset_resize(b, bit + 1)) return;
    b->words[bit >> 5] |= 1u << (bit & 31u);
}
void bitset_clear(bitset *b, uint32_t bit) {
    if (bit < b->nbits) b->words[bit >> 5] &= ~(1u << (bit & 31u));
}
int bitset_test(const bitset *b, uint32_t bit) {
    return bit < b->nbits && (b->words[bit >> 5] & (1u << (bit & 31u))) != 0;
}
uint32_t bitset_count(const bitset *b) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < (b->nbits + 31u) >> 5; i++) {
        uint32_t x = b->words[i];
        while (x) { x &= x - 1; n++; }
    }
    return n;
}
void bitset_free(bitset *b) {
    if (b->words) mem_region_free(b->tag, b->words, (size_t)b->cap_words * 4);
    b->words = 0; b->nbits = b->cap_words = 0;
}

void strbuf_init(strbuf *b, uint8_t tag) { b->data = 0; b->len = b->cap = 0; b->tag = tag; }
int strbuf_reserve(strbuf *b, uint32_t extra) {
    uint32_t need;
    if (extra > UINT32_MAX - b->len - 1u) return 0;
    need = b->len + extra + 1u;
    if (need <= b->cap) return 1;
    uint32_t nc = b->cap ? b->cap * 2 : 16;
    while (nc < need) {
        if (nc > UINT32_MAX / 2) { nc = need; break; }
        nc *= 2;
    }
    if (nc < need) return 0;
    uint8_t *nd = mem_region(b->tag, nc);
    if (!nd) return 0;
    if (b->data) {
        memcpy(nd, b->data, b->len);
        mem_region_free(b->tag, b->data, b->cap);
    }
    b->data = nd; b->cap = nc;
    b->data[b->len] = 0;
    return 1;
}
int strbuf_append(strbuf *b, const void *s, uint32_t len) {
    if (!b || (!s && len)) return 0;
    if (!strbuf_reserve(b, len)) return 0;
    if (len) memcpy(b->data + b->len, s, len);
    b->len += len; b->data[b->len] = 0;
    return 1;
}
int strbuf_append_cstr(strbuf *b, const char *s) {
    return s ? strbuf_append(b, s, (uint32_t)strlen(s)) : 0;
}
void strbuf_truncate(strbuf *b, uint32_t len) {
    if (len >= b->len) return;
    b->len = len;
    if (b->data) b->data[len] = 0;
}
const char *strbuf_cstr(const strbuf *b) {
    if (!b || !b->data) return "";
    return (const char *)b->data;
}
void strbuf_free(strbuf *b) {
    if (b->data) mem_region_free(b->tag, b->data, b->cap);
    b->data = 0; b->len = b->cap = 0;
}
