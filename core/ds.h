#ifndef DS_H
#define DS_H
#include "mem.h"

typedef struct { uint8_t *data; uint32_t len, cap; uint8_t tag; } vec;
void  vec_init(vec *v, uint8_t tag);
void *vec_push(vec *v, uint32_t esz);
void *vec_at(const vec *v, uint32_t esz, uint32_t i);
void  vec_free(vec *v, uint32_t esz);

typedef struct { uint32_t *slots; uint32_t cap, count; uint8_t tag; } u32map;
void     u32map_init(u32map *m, uint8_t tag);
int      u32map_put(u32map *m, uint32_t key, uint32_t val);
int      u32map_get(const u32map *m, uint32_t key, uint32_t *val);
void     u32map_free(u32map *m);

typedef struct { const char *str; uint32_t len, hash; } atom_entry;
typedef struct { arena a; vec entries; uint32_t *table; uint32_t tcap; uint8_t tag; } atoms;
int         atoms_init(atoms *t, uint8_t tag);
uint32_t    atom_intern(atoms *t, const char *s, uint32_t len);
const char *atom_str(const atoms *t, uint32_t id, uint32_t *len);
uint32_t    atoms_count(const atoms *t);
void        atoms_free(atoms *t);
uint32_t    hash_bytes(const char *s, uint32_t len);

typedef struct { uint32_t *words; uint32_t nbits, cap_words; uint8_t tag; } bitset;
void bitset_init(bitset *b, uint8_t tag);
int  bitset_resize(bitset *b, uint32_t nbits);
void bitset_set(bitset *b, uint32_t bit);
void bitset_clear(bitset *b, uint32_t bit);
int  bitset_test(const bitset *b, uint32_t bit);
uint32_t bitset_count(const bitset *b);
void bitset_free(bitset *b);

typedef struct { uint8_t *data; uint32_t len, cap; uint8_t tag; } strbuf;
void strbuf_init(strbuf *b, uint8_t tag);
int  strbuf_reserve(strbuf *b, uint32_t extra);
int  strbuf_append(strbuf *b, const void *s, uint32_t len);
int  strbuf_append_cstr(strbuf *b, const char *s);
void strbuf_truncate(strbuf *b, uint32_t len);
const char *strbuf_cstr(const strbuf *b);
void strbuf_free(strbuf *b);
#endif
