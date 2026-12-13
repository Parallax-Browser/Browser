#ifndef MEM_H
#define MEM_H
#include <stddef.h>
#include <stdint.h>

enum { MEM_CORE, MEM_NET, MEM_PARSE, MEM_DOM, MEM_STYLE, MEM_LAYOUT,
       MEM_PAINT, MEM_JS, MEM_IMG, MEM_N };

typedef struct { size_t cur[MEM_N], peak[MEM_N]; } mem_stats;
extern mem_stats g_mem;
void   mem_track(uint8_t tag, ptrdiff_t delta);
size_t mem_total(void);
void   mem_report_csv(void (*out)(const char *line));

void *mem_region(uint8_t tag, size_t n);
void  mem_region_free(uint8_t tag, void *p, size_t n);

typedef struct arena_chunk { struct arena_chunk *next; size_t size, used; } arena_chunk;
typedef struct { arena_chunk *head; size_t chunk_size; uint8_t tag; } arena;
void  arena_init(arena *a, uint8_t tag, size_t chunk_size);
void *arena_alloc(arena *a, size_t n, size_t align);
void  arena_reset(arena *a);
typedef struct { arena_chunk *head; size_t used; } arena_pos;
static inline arena_pos arena_mark(const arena *a) { arena_pos m = { a->head, a->head ? a->head->used : 0 }; return m; }
void  arena_release(arena *a, arena_pos m);
void  arena_free(arena *a);

#define POOL_SHIFT 8
#define POOL_BLOCK (1u << POOL_SHIFT)
typedef struct { uint8_t **block; uint32_t nblock, capblock, esz, cap, high, free_head; uint32_t *active; uint32_t active_words; uint8_t tag; } pool;
void     pool_init(pool *p, uint8_t tag, uint32_t esz);
uint32_t pool_alloc(pool *p);
void     pool_release(pool *p, uint32_t idx);
static inline void *pool_get(const pool *p, uint32_t idx) { return p->block[(idx - 1) >> POOL_SHIFT] + (size_t)((idx - 1) & (POOL_BLOCK - 1)) * p->esz; }
void     pool_free(pool *p);

typedef struct { uint8_t *data; uint32_t block_size, cap, high, free_head; uint32_t *active; uint32_t active_words; uint8_t tag; } slab;
typedef struct { uint32_t capacity, high, free_count; } slab_metrics;
void  slab_init(slab *s, uint8_t tag, uint32_t block_size);
uint32_t slab_alloc(slab *s);
void *slab_get(const slab *s, uint32_t id);
void  slab_release(slab *s, uint32_t id);
slab_metrics slab_metrics_get(const slab *s);
void  slab_free(slab *s);
#endif
