#include "../include/parallax_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef GEKKO
#include <ogc/cache.h>
#endif

enum { SHT_SYMTAB = 2, SHT_RELA = 4, SHT_NOBITS = 8, SHF_ALLOC = 2 };
enum { R_NONE = 0, R_ADDR32 = 1, R_ADDR24 = 2, R_ADDR16_LO = 4, R_ADDR16_HI = 5, R_ADDR16_HA = 6, R_REL24 = 10, R_REL14 = 11, R_UADDR32 = 24, R_REL32 = 26 };
#define STUB 16u

typedef struct { const uint8_t *file; size_t length; uint32_t shoff, shnum; } elf;
typedef struct { uint32_t type, flags, offset, size, link, info, align, entsize; } section;

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }
static int fail(char *error, size_t n, const char *what, const char *detail) { if (error && n) snprintf(error, n, "%s%s%s", what, detail ? ": " : "", detail ? detail : ""); return 0; }

static int inside(const elf *e, uint32_t offset, uint32_t size) { return offset <= e->length && size <= e->length - offset; }
static int read_section(const elf *e, uint32_t i, section *s) {
    if (i >= e->shnum) return 0;
    const uint8_t *h = e->file + e->shoff + i * 40u;
    s->type = get32(h + 4); s->flags = get32(h + 8); s->offset = get32(h + 16); s->size = get32(h + 20); s->link = get32(h + 24);
    s->info = get32(h + 28); s->align = get32(h + 32); s->entsize = get32(h + 36);
    return s->type == SHT_NOBITS || inside(e, s->offset, s->size);
}
static int open_elf(elf *e, const void *file, size_t length) {
    const uint8_t *f = file;
    if (length < 52 || memcmp(f, "\177ELF", 4) || f[4] != 1 || f[5] != 2 || get16(f + 16) != 1 || get16(f + 18) != 20 || get16(f + 46) != 40) return 0;
    e->file = f; e->length = length; e->shoff = get32(f + 32); e->shnum = get16(f + 48);
    return e->shnum && inside(e, e->shoff, e->shnum * 40u);
}
static int layout(const elf *e, uint32_t *at, uint32_t *image, uint32_t *symtab) {
    uint32_t size = 0; section s; *symtab = 0;
    for (uint32_t i = 0; i < e->shnum; i++) {
        if (!read_section(e, i, &s)) return 0;
        if (s.type == SHT_SYMTAB) *symtab = i;
        if (!(s.flags & SHF_ALLOC)) continue;
        uint32_t a = s.align ? s.align : 1;
        if (a & (a - 1) || a > 4096 || s.size > 0x4000000u || size > 0x4000000u) return 0;
        size = (size + a - 1) & ~(a - 1); if (at) at[i] = size; size += s.size;
    }
    *image = (size + 31u) & ~31u;
    return *symtab != 0;
}
size_t plx_module_size(const void *file, size_t length) {
    elf e; uint32_t image, symtab; section s;
    if (!open_elf(&e, file, length) || !layout(&e, 0, &image, &symtab) || !read_section(&e, symtab, &s)) return 0;
    return (size_t)image + (size_t)(s.size / 16u) * STUB + 4096;
}
static const void *lookup(const plx_import *imports, unsigned count, const char *name) {
    unsigned lo = 0, hi = count;
    while (lo < hi) { unsigned m = lo + (hi - lo) / 2; int c = strcmp(name, imports[m].name); if (!c) return imports[m].address; if (c < 0) hi = m; else lo = m + 1; }
    return 0;
}

const plx_api *plx_module_load(const void *file, size_t length, void *memory, size_t capacity,
                               const plx_import *imports, unsigned count, char *error, size_t error_size) {
    elf e; section sym, str, s, rel; uint32_t image, symtab;
    if (!open_elf(&e, file, length)) { fail(error, error_size, "not a PowerPC relocatable module", 0); return 0; }
    uint32_t *at = calloc(e.shnum, sizeof *at), *value = 0, *stub = 0; const plx_api *api = 0;
    if (!at || !layout(&e, at, &image, &symtab) || !read_section(&e, symtab, &sym) || !read_section(&e, sym.link, &str) || sym.entsize != 16) { fail(error, error_size, "damaged module", 0); goto out; }
    size_t need = plx_module_size(file, length);
    uint8_t *mem = (uint8_t *)(((uintptr_t)memory + 31) & ~(uintptr_t)31);
    if (!memory || capacity < need) { fail(error, error_size, "not enough memory for the module", 0); goto out; }
    uint32_t base = (uint32_t)(uintptr_t)mem, nsym = sym.size / 16u, stubs = 0;
    value = calloc(nsym ? nsym : 1, sizeof *value); stub = calloc(nsym ? nsym : 1, sizeof *stub);
    if (!value || !stub) { fail(error, error_size, "out of memory", 0); goto out; }
    memset(mem, 0, image);
    for (uint32_t i = 0; i < e.shnum; i++) if (read_section(&e, i, &s) && (s.flags & SHF_ALLOC) && s.type != SHT_NOBITS) memcpy(mem + at[i], e.file + s.offset, s.size);
    uint32_t entry = 0;
    for (uint32_t i = 1; i < nsym; i++) {
        const uint8_t *p = e.file + sym.offset + i * 16u;
        uint32_t name = get32(p), v = get32(p + 4), where = get16(p + 14), bind = p[12] >> 4;
        const char *n = name < str.size ? (const char *)e.file + str.offset + name : "";
        if (name && (name >= str.size || !memchr(n, 0, str.size - name))) { fail(error, error_size, "damaged module", 0); goto out; }
        if (where == 0) {
            const void *a = lookup(imports, count, n);
            if (!a && bind != 2) { fail(error, error_size, "the program does not provide", n); goto out; }
            value[i] = (uint32_t)(uintptr_t)a;
        } else if (where == 0xfff1) value[i] = v;
        else if (where < e.shnum && read_section(&e, where, &s)) {
            value[i] = base + at[where] + v;
            if ((s.flags & SHF_ALLOC) && !strcmp(n, "plx_get_api")) entry = value[i];
        } else { fail(error, error_size, "unsupported symbol", n); goto out; }
    }
    for (uint32_t i = 0; i < e.shnum; i++) {
        if (!read_section(&e, i, &rel) || rel.type != SHT_RELA) continue;
        if (!read_section(&e, rel.info, &s) || !(s.flags & SHF_ALLOC)) continue;
        for (uint32_t k = 0; k + 12 <= rel.size; k += 12) {
            const uint8_t *r = e.file + rel.offset + k;
            uint32_t offset = get32(r), info = get32(r + 4), addend = get32(r + 8), index = info >> 8, type = info & 255;
            if (index >= nsym || offset > s.size || s.size - offset < (type == R_ADDR16_LO || type == R_ADDR16_HI || type == R_ADDR16_HA ? 2u : 4u)) { fail(error, error_size, "damaged relocation", 0); goto out; }
            uint8_t *p = mem + at[rel.info] + offset; uint32_t here = base + at[rel.info] + offset, v = value[index] + addend;
            switch (type) {
            case R_NONE: break;
            case R_ADDR32: case R_UADDR32: put32(p, v); break;
            case R_REL32: put32(p, v - here); break;
            case R_ADDR16_LO: put16(p, v); break;
            case R_ADDR16_HI: put16(p, v >> 16); break;
            case R_ADDR16_HA: put16(p, (v + 0x8000u) >> 16); break;
            case R_ADDR24:
                if (v >= 0x02000000u && v < 0xfe000000u) { fail(error, error_size, "absolute branch out of range", 0); goto out; }
                put32(p, (get32(p) & 0xfc000003u) | (v & 0x03fffffcu)); break;
            case R_REL14: {
                uint32_t d = v - here; if (d + 0x8000u >= 0x10000u) { fail(error, error_size, "short branch out of range", 0); goto out; }
                put32(p, (get32(p) & 0xffff0003u) | (d & 0xfffcu)); break;
            }
            case R_REL24: {
                uint32_t d = v - here;
                if (d + 0x02000000u >= 0x04000000u) {
                    if (addend) { fail(error, error_size, "far branch with an offset", 0); goto out; }
                    if (!stub[index]) {
                        uint8_t *t = mem + image + stubs * STUB;
                        put32(t, 0x3d800000u | (v >> 16)); put32(t + 4, 0x618c0000u | (v & 0xffffu)); put32(t + 8, 0x7d8903a6u); put32(t + 12, 0x4e800420u);
                        stub[index] = base + image + stubs++ * STUB;
                    }
                    d = stub[index] - here;
                    if (d + 0x02000000u >= 0x04000000u) { fail(error, error_size, "module too large", 0); goto out; }
                }
                put32(p, (get32(p) & 0xfc000003u) | (d & 0x03fffffcu)); break;
            }
            default: fail(error, error_size, "unsupported relocation", 0); goto out;
            }
        }
    }
    if (!entry) { fail(error, error_size, "the module has no entry point", 0); goto out; }
#ifdef GEKKO
    DCFlushRange(mem, image + stubs * STUB); ICInvalidateRange(mem, image + stubs * STUB);
#else
    __builtin___clear_cache((char *)mem, (char *)mem + image + stubs * STUB);
#endif
    api = ((const plx_api *(*)(void))(uintptr_t)entry)();
out:
    free(at); free(value); free(stub);
    return api;
}
