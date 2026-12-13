#include "mem.h"
#include "../platform/platform.h"
#include <string.h>

mem_stats g_mem;

void mem_track(uint8_t tag, ptrdiff_t d) {
    size_t now = __atomic_add_fetch(&g_mem.cur[tag], (size_t)d, __ATOMIC_RELAXED);
    if (now > __atomic_load_n(&g_mem.peak[tag], __ATOMIC_RELAXED)) __atomic_store_n(&g_mem.peak[tag], now, __ATOMIC_RELAXED);
}
size_t mem_total(void) { size_t s = 0; for (int i = 0; i < MEM_N; i++) s += g_mem.cur[i]; return s; }

void mem_report_csv(void (*out)(const char *)) {
    static const char *nm[MEM_N] = {"core","net","parse","dom","style","layout","paint","js","img"};
    char b[96];
    for (int i = 0; i < MEM_N; i++) {
        char *p = b; const char *s = nm[i]; while (*s) *p++ = *s++;
        *p++ = ',';
        size_t v[2] = { g_mem.cur[i], g_mem.peak[i] };
        for (int k = 0; k < 2; k++) {
            char t[24]; int n = 0; size_t x = v[k];
            do { t[n++] = (char)('0' + x % 10); x /= 10; } while (x);
            while (n) *p++ = t[--n];
            *p++ = k ? '\0' : ',';
        }
        out(b);
    }
}

void *mem_region(uint8_t tag, size_t n) {
    void *p = plat_alloc(n);
    if (p) mem_track(tag, (ptrdiff_t)n);
    return p;
}
void mem_region_free(uint8_t tag, void *p, size_t n) {
    if (!p) return;
    plat_free(p, n); mem_track(tag, -(ptrdiff_t)n);
}

void arena_init(arena *a, uint8_t tag, size_t chunk_size) {
    a->head = 0; a->tag = tag; a->chunk_size = chunk_size < 4096 ? 4096 : chunk_size;
}
static arena_chunk *chunk_new(arena *a, size_t need) {
    size_t sz = a->chunk_size;
    if (need + sizeof(arena_chunk) > sz) sz = need + sizeof(arena_chunk);
    arena_chunk *c = mem_region(a->tag, sz);
    if (!c) return 0;
    c->size = sz; c->used = sizeof(arena_chunk); c->next = a->head; a->head = c;
    return c;
}
void *arena_alloc(arena *a, size_t n, size_t align) {
    if (!align) align = 1;
    arena_chunk *c = a->head;
    size_t off = c ? (c->used + align - 1) & ~(align - 1) : 0;
    if (!c || off + n > c->size) {
        c = chunk_new(a, n + align);
        if (!c) return 0;
        off = (c->used + align - 1) & ~(align - 1);
    }
    c->used = off + n;
    return (uint8_t *)c + off;
}
void arena_reset(arena *a) {
    arena_chunk *c = a->head, *n;
    if (!c) return;
    arena_chunk *oldest = c;
    while (oldest->next) oldest = oldest->next;
    for (; c != oldest; c = n) { n = c->next; mem_region_free(a->tag, c, c->size); }
    memset((uint8_t *)oldest + sizeof(arena_chunk), 0, oldest->size - sizeof(arena_chunk));
    oldest->used = sizeof(arena_chunk);
    a->head = oldest;
}
void arena_release(arena *a, arena_pos m) {
    while (a->head && a->head != m.head) { arena_chunk *n = a->head->next; mem_region_free(a->tag, a->head, a->head->size); a->head = n; }
    if (!a->head) return;
    memset((uint8_t *)a->head + m.used, 0, a->head->used - m.used); a->head->used = m.used;
}
void arena_free(arena *a) {
    arena_chunk *c = a->head, *n;
    for (; c; c = n) { n = c->next; mem_region_free(a->tag, c, c->size); }
    a->head = 0;
}

void pool_init(pool *p, uint8_t tag, uint32_t esz) {
    memset(p, 0, sizeof *p); p->esz = esz < 4 ? 4 : esz; p->tag = tag;
}
static int pool_grow(pool *p) {
    if (p->cap > UINT32_MAX - POOL_BLOCK || p->esz > UINT32_MAX / POOL_BLOCK) return 0;
    if (p->nblock == p->capblock) {
        uint32_t n = p->capblock ? p->capblock * 2 : 16;
        uint8_t **b = mem_region(p->tag, n * sizeof *b); if (!b) return 0;
        if (p->block) { memcpy(b, p->block, p->nblock * sizeof *b); mem_region_free(p->tag, p->block, p->capblock * sizeof *b); }
        p->block = b; p->capblock = n;
    }
    uint32_t nw = (p->cap + POOL_BLOCK + 31u) >> 5;
    if (nw > p->active_words) {
        uint32_t want = p->active_words * 2 > nw ? p->active_words * 2 : nw;
        uint32_t *na = mem_region(p->tag, (size_t)want * 4); if (!na) return 0;
        memset(na, 0, (size_t)want * 4);
        if (p->active) { memcpy(na, p->active, (size_t)p->active_words * 4); mem_region_free(p->tag, p->active, (size_t)p->active_words * 4); }
        p->active = na; p->active_words = want;
    }
    uint8_t *nd = mem_region(p->tag, (size_t)POOL_BLOCK * p->esz); if (!nd) return 0;
    p->block[p->nblock++] = nd; p->cap += POOL_BLOCK; return 1;
}
uint32_t pool_alloc(pool *p) {
    uint32_t i;
    if (p->free_head) {
        i = p->free_head;
        memcpy(&p->free_head, pool_get(p, i), 4);
    } else {
        if (p->high == p->cap && !pool_grow(p)) return 0;
        i = ++p->high;
    }
    p->active[(i - 1) >> 5] |= 1u << ((i - 1) & 31u);
    memset(pool_get(p, i), 0, p->esz);
    return i;
}
void pool_release(pool *p, uint32_t idx) {
    if (!idx || idx > p->high || !p->block) return;
    uint32_t word = (idx - 1) >> 5, bit = (idx - 1) & 31u;
    if (!((p->active[word] >> bit) & 1u)) return;
    p->active[word] &= ~(1u << bit);
    memcpy(pool_get(p, idx), &p->free_head, 4);
    p->free_head = idx;
}
void pool_free(pool *p) {
    for (uint32_t i = 0; i < p->nblock; i++) mem_region_free(p->tag, p->block[i], (size_t)POOL_BLOCK * p->esz);
    if (p->block) mem_region_free(p->tag, p->block, p->capblock * sizeof *p->block);
    if (p->active) mem_region_free(p->tag, p->active, (size_t)p->active_words * 4);
    p->block = 0; p->active = 0;
    p->nblock = p->capblock = p->active_words = p->cap = p->high = p->free_head = 0;
}

void slab_init(slab *s, uint8_t tag, uint32_t block_size) {
    s->data = 0; s->block_size = block_size < 4 ? 4 : block_size;
    s->cap = s->high = s->free_head = s->active_words = 0;
    s->active = 0; s->tag = tag;
}
static int slab_grow(slab *s) {
    uint32_t nc = s->cap ? s->cap * 2 : 64;
    if (nc < s->cap || nc > UINT32_MAX / s->block_size) return 0;
    uint8_t *nd = mem_region(s->tag, (size_t)nc * s->block_size);
    if (!nd) return 0;
    if (s->data) {
        memcpy(nd, s->data, (size_t)s->cap * s->block_size);
        mem_region_free(s->tag, s->data, (size_t)s->cap * s->block_size);
    }
    uint32_t nw = (nc + 31u) >> 5;
    if (nw > s->active_words) {
        uint32_t *na = mem_region(s->tag, (size_t)nw * 4);
        if (!na) { mem_region_free(s->tag, nd, (size_t)nc * s->block_size); return 0; }
        if (s->active) {
            memcpy(na, s->active, (size_t)s->active_words * 4);
            mem_region_free(s->tag, s->active, (size_t)s->active_words * 4);
        }
        s->active = na; s->active_words = nw;
    }
    s->data = nd; s->cap = nc;
    return 1;
}
uint32_t slab_alloc(slab *s) {
    if (s->free_head) {
        uint32_t id = s->free_head;
        memcpy(&s->free_head, s->data + (size_t)(id - 1) * s->block_size, 4);
        memset(s->data + (size_t)(id - 1) * s->block_size, 0, s->block_size);
        s->active[(id - 1) >> 5] |= 1u << ((id - 1) & 31u);
        return id;
    }
    if (s->high == s->cap && !slab_grow(s)) return 0;
    uint32_t id = ++s->high;
    s->active[(id - 1) >> 5] |= 1u << ((id - 1) & 31u);
    memset(s->data + (size_t)(id - 1) * s->block_size, 0, s->block_size);
    return id;
}
void *slab_get(const slab *s, uint32_t id) {
    if (!id || id > s->high) return 0;
    uint32_t word = (id - 1) >> 5, bit = (id - 1) & 31u;
    if (!((s->active[word] >> bit) & 1u)) return 0;
    return s->data + (size_t)(id - 1) * s->block_size;
}
void slab_release(slab *s, uint32_t id) {
    if (!id || id > s->high || !s->data) return;
    uint32_t word = (id - 1) >> 5, bit = (id - 1) & 31u;
    if (!((s->active[word] >> bit) & 1u)) return;
    s->active[word] &= ~(1u << bit);
    memcpy(s->data + (size_t)(id - 1) * s->block_size, &s->free_head, 4);
    s->free_head = id;
}
slab_metrics slab_metrics_get(const slab *s) {
    slab_metrics m = { s->cap, s->high, 0 };
    if (!s->data) return m;
    for (uint32_t id = s->free_head; id; ) {
        m.free_count++;
        memcpy(&id, s->data + (size_t)(id - 1) * s->block_size, 4);
    }
    return m;
}
void slab_free(slab *s) {
    if (s->data) mem_region_free(s->tag, s->data, (size_t)s->cap * s->block_size);
    if (s->active) mem_region_free(s->tag, s->active, (size_t)s->active_words * 4);
    s->data = 0; s->active = 0;
    s->active_words = s->cap = s->high = s->free_head = 0;
}
