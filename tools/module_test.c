#include "../include/parallax_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

typedef struct { int version; int (*run)(const char *script, char *out, size_t cap); int (*twice)(int x); unsigned long long (*divide)(unsigned long long a, unsigned long long b); } probe;

static int passed, total;
#define CHECK(c) do { total++; if (c) passed++; else printf("FAIL %d %s\n", __LINE__, #c); } while (0)

static const char SCRIPT[] =
    "function f(n){return n<2?n:f(n-1)+f(n-2)}var s=0;for(var i=0;i<200000;i++)s+=i&7;"
    "function* g(){yield 1;yield 2}var a=[...g()];async function h(){return 3}"
    "[f(18),s,a.join(),Math.sqrt(2).toFixed(6),'aXbXc'.split(/x/i).join('-'),JSON.stringify({d:1.5}),(123456789012345n*98765n).toString(),typeof h().then,"
    "(function(){try{function r(){r()}r()}catch(e){return e.name}})()].join(' ')";

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)n); if (!file || fread(file, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    size_t need = plx_module_size(file, (size_t)n); CHECK(need > 100000);
    char err[200] = "", out[512], want[512];
    snprintf(want, sizeof want, "2584 700000 1,2 1.414214 a-b-c {\"d\":1.5} %llu function RangeError", 123456789012345ull * 98765ull);
    static const unsigned long places[] = { 0, 0x70000000ul };
    for (int k = 0; k < 2; k++) {
        void *mem = mmap((void *)places[k], need, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(mem != MAP_FAILED); if (mem == MAP_FAILED) continue;
        printf("module at %p, %u KB\n", mem, (unsigned)(need / 1024));
        const probe *p = (const probe *)plx_module_load(file, (size_t)n, mem, need, plx_imports, plx_import_count, err, sizeof err);
        if (!p) printf("load failed: %s\n", err);
        CHECK(p != 0); if (!p) continue;
        CHECK(p->version == 41);
        CHECK(p->twice(21) == 42);
        CHECK(p->divide(1000000000000ull, 7) == 142857142857ull);
        CHECK(p->run(SCRIPT, out, sizeof out));
        if (strcmp(out, want)) printf("got '%s'\nwant '%s'\n", out, want);
        CHECK(!strcmp(out, want));
    }
    CHECK(plx_module_load(file, 100, file, need, plx_imports, plx_import_count, err, sizeof err) == 0);
    CHECK(plx_module_load(file, (size_t)n, 0, 0, plx_imports, plx_import_count, err, sizeof err) == 0);
    void *mem = mmap(0, need, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(plx_module_load(file, (size_t)n, mem, need, plx_imports, 0, err, sizeof err) == 0 && strstr(err, "does not provide"));
    printf("module loader,%d,%d\n", passed, total);
    return passed != total;
}
