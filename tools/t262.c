#define _POSIX_C_SOURCE 200809L
#include "../js/es3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return 0; } size_t r = fread(b, 1, (size_t)n, f); b[r] = 0; fclose(f); return b;
}
static int has(const char *meta, const char *word) { return meta && strstr(meta, word) != 0; }
static int run_one(const char *root, const char *src, const char *meta, int strict, int async) {
    JS *J = js_new(); if (!J) return 0; J->ops_limit = 20000000; jv r; char path[1024];
    static const char *const base[] = { "sta.js", "assert.js" };
    for (int i = 0; i < 2; i++) { snprintf(path, sizeof path, "%s/harness/%s", root, base[i]); char *h = slurp(path); if (!h || js_run(J, h, (uint32_t)strlen(h), &r)) return 0; }
    const char *inc = meta ? strstr(meta, "includes:") : 0;
    if (inc) for (const char *p = inc + 9, *e = strstr(p, "\n"); ; ) {
        while (*p == ' ' || *p == '[' || *p == ',' || *p == '\n' || *p == '-') p++;
        const char *q = p; while (*q && *q != ',' && *q != ']' && *q != '\n' && *q != ' ') q++;
        if (q - p < 4 || strncmp(q - 3, ".js", 3)) break;
        snprintf(path, sizeof path, "%s/harness/%.*s", root, (int)(q - p), p); char *h = slurp(path); if (!h || js_run(J, h, (uint32_t)strlen(h), &r)) return 0;
        p = q; (void)e;
    }
    if (async) {
        static const char pre[] = "var __out = []; function print(s) { __out.push(String(s)); }";
        if (js_run(J, pre, sizeof pre - 1, &r)) return 0;
        snprintf(path, sizeof path, "%s/harness/doneprintHandle.js", root); char *h = slurp(path); if (!h || js_run(J, h, (uint32_t)strlen(h), &r)) return 0;
    }
    size_t n = strlen(src) + 20; char *code = malloc(n); if (!code) return 0; snprintf(code, n, "%s%s", strict ? "\"use strict\";\n" : "", src);
    int threw = js_run(J, code, (uint32_t)strlen(code), &r); char msg[512] = ""; if (threw) js_exc_text(J, msg, sizeof msg);
    const char *neg = meta ? strstr(meta, "negative:") : 0;
    if (threw && !neg && getenv("T262_VERBOSE")) { printf("    %s\n", msg); fflush(stdout); }
    if (!neg && async) {
        if (threw || J->halted) return 0;
        if (js_run(J, "__out.join()", 12, &r)) return 0;
        jstr *o; char b[256] = ""; if (js_to_string(J, r, &o)) return 0; uint32_t l = js_str_to_utf8(o, b, sizeof b - 1); b[l < sizeof b - 1 ? l : sizeof b - 1] = 0;
        if (strcmp(b, "Test262:AsyncTestComplete")) { if (getenv("T262_VERBOSE")) { printf("    async: %.120s\n", b); fflush(stdout); } return 0; }
        return 1;
    }
    if (!neg) return !threw && !J->halted;
    const char *ty = strstr(neg, "type:"); if (!ty || !threw) return 0; ty += 5; while (*ty == ' ') ty++;
    size_t l = strcspn(ty, " \r\n"); return !strncmp(msg, ty, l);
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: t262 <test262> <list> [errors]\n"); return 2; }
    FILE *list = fopen(argv[2], "r"), *bad = argc > 3 ? fopen(argv[3], "w") : 0; if (!list) return 2;
    char rel[1024], path[2048]; int total = 0, pass = 0, skip = 0;
    while (fgets(rel, sizeof rel, list)) {
        rel[strcspn(rel, "\r\n")] = 0; if (!*rel) continue;
        snprintf(path, sizeof path, "%s/%s", argv[1], rel); char *src = slurp(path); if (!src) continue;
        char *a = strstr(src, "/*---"), *z = a ? strstr(a, "---*/") : 0; char *meta = 0;
        if (a && z) { meta = malloc((size_t)(z - a) + 1); memcpy(meta, a, (size_t)(z - a)); meta[z - a] = 0; }
        const char *flags = meta ? strstr(meta, "flags:") : 0; char fl[128] = ""; if (flags) snprintf(fl, sizeof fl, "%.*s", (int)strcspn(flags, "\n"), flags);
        if (has(fl, "module") || has(fl, "raw")) { skip++; free(src); free(meta); continue; }
        total++;
        fflush(0);
        pid_t pid = fork();
        if (pid == 0) { alarm(5); int as = has(fl, "async"); int ok = run_one(argv[1], src, meta, has(fl, "onlyStrict"), as); _exit(ok ? 0 : 1); }
        int st = 0; waitpid(pid, &st, 0);
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0) pass++; else if (bad) fprintf(bad, "%s%s\n", rel, WIFEXITED(st) ? "" : " [crash/timeout]");
        free(src); free(meta);
    }
    printf("test262: %d/%d passed (%d skipped)\n", pass, total, skip);
    if (bad) fclose(bad); fclose(list); return 0;
}
