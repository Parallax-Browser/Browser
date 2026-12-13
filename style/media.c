#include "media.h"
#include "cssvalues.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static const char *ws(const char *p) { while (*p && isspace((unsigned char)*p)) p++; return p; }
static const char *word(const char *p, char *out, size_t cap) {
    size_t n = 0; p = ws(p); while (*p && (isalnum((unsigned char)*p) || *p == '-')) { if (n + 1 < cap) out[n++] = (char)tolower((unsigned char)*p); p++; } out[n] = 0; return p;
}
static int media_len(const char *val, int vw, int vh, double *out) {
    if (strchr(val, '(')) { cs_calc_ctx c = { 16, 16, vw, vh }; double px = 0, pct = 0; if (!cs_calc_eval(val, &c, &px, &pct) || pct != 0) return 0; *out = px; return 1; }
    char *e; double x = strtod(val, &e); if (e == val) return 0;
    if (!strncmp(e, "em", 2) || !strncmp(e, "rem", 3)) x *= 16; else if (*e && !isspace((unsigned char)*e) && strncmp(e, "px", 2)) return 0;
    *out = x; return 1;
}
static int feature(const char *name, const char *val, int vw, int vh) {
    int min = !strncmp(name, "min-", 4), max = !strncmp(name, "max-", 4); const char *n = name + (min || max ? 4 : 0);
    if (!strcmp(n, "width") || !strcmp(n, "height") || !strcmp(n, "device-width") || !strcmp(n, "device-height")) {
        int have = strstr(n, "width") ? vw : vh; if (!*val) return have > 0;
        double x; if (!media_len(val, vw, vh, &x)) return 0;
        return min ? have >= x : max ? have <= x : have == x;
    }
    if (!strcmp(n, "color")) return !*val ? 1 : min ? 8 >= atoi(val) : max ? 8 <= atoi(val) : atoi(val) == 8;
    if (!strcmp(n, "monochrome")) return !*val ? 0 : min ? 0 >= atoi(val) : max ? 1 : atoi(val) == 0;
    if (!strcmp(name, "orientation")) return !strcmp(val, vh >= vw ? "portrait" : "landscape");
    if (!strcmp(name, "prefers-color-scheme")) return !strcmp(val, "light");
    if (!strcmp(name, "prefers-reduced-motion")) return !strcmp(val, "no-preference");
    if (!strcmp(name, "prefers-contrast") || !strcmp(name, "prefers-reduced-transparency") || !strcmp(name, "prefers-reduced-data")) return !strcmp(val, "no-preference");
    if (!strcmp(name, "forced-colors")) return !strcmp(val, "none");
    if (!strcmp(name, "hover") || !strcmp(name, "any-hover")) return !*val || !strcmp(val, "hover");
    if (!strcmp(name, "pointer") || !strcmp(name, "any-pointer")) return !*val || !strcmp(val, "fine");
    if (!strcmp(name, "display-mode")) return !strcmp(val, "browser");
    if (!strcmp(name, "scripting")) return !*val || !strcmp(val, "enabled");
    if (!strcmp(name, "update")) return !*val || !strcmp(val, "fast");
    if (!strcmp(n, "resolution") || !strcmp(n, "-webkit-device-pixel-ratio") || !strcmp(n, "-webkit-min-device-pixel-ratio") || !strcmp(n, "-webkit-max-device-pixel-ratio")) {
        if (!*val) return 1; double x = atof(val); if (strstr(val, "dpi")) x /= 96; else if (strstr(val, "dpcm")) x /= 37.8;
        int lo = min || strstr(name, "-min-"), hi = max || strstr(name, "-max-"); return lo ? 1 >= x : hi ? 1 <= x : x == 1;
    }
    if (!strcmp(n, "aspect-ratio") || !strcmp(n, "device-aspect-ratio")) {
        char *e; double a = strtod(val, &e), b = 1; if (*e == '/') b = atof(e + 1); if (a <= 0 || b <= 0 || vh <= 0) return 0;
        double r = (double)vw / vh, w = a / b; return min ? r >= w : max ? r <= w : r == w;
    }
    return -1;
}
static double range_num(const char *v, int vw, int vh) { double x = 0; media_len(v, vw, vh, &x); return x; }
static int range_feature(const char *in, int vw, int vh) {
    char part[3][40]; int np = 0, op[2] = { 0, 0 }; size_t n = 0;
    for (const char *p = in;; p++) {
        if (*p == '<' || *p == '>' || *p == '=' || !*p) {
            part[np][n] = 0; np++; n = 0; if (!*p) break; if (np > 2) return 0;
            int k = *p == '<' ? 1 : *p == '>' ? 3 : 5; if (k != 5 && p[1] == '=') { k++; p++; } op[np - 1] = k; continue; }
        if (!isspace((unsigned char)*p) && n + 1 < sizeof part[0]) part[np][n++] = (char)tolower((unsigned char)*p);
    }
    if (np < 2) return 0;
    int name = -1; for (int i = 0; i < np; i++) if (!strcmp(part[i], "width") || !strcmp(part[i], "height")) name = i;
    if (name < 0) return 0;
    double have = part[name][0] == 'w' ? vw : vh; int ok = 1;
    for (int i = 0; i + 1 < np; i++) {
        double a = i == name ? have : range_num(part[i], vw, vh), b = i + 1 == name ? have : range_num(part[i + 1], vw, vh);
        int o = op[i]; ok = ok && (o == 1 ? a < b : o == 2 ? a <= b : o == 3 ? a > b : o == 4 ? a >= b : a == b);
    }
    return ok;
}
static int one(const char *p, int vw, int vh) {
    int neg = 0, ok = 1, any = 0, alt = 0, orf = 0; char w[40];
    for (;;) {
        p = ws(p); if (!*p) break;
        if (*p == '(') {
            { const char *q = p + 1; int range = 0; while (*q && *q != ')' && *q != ':') { if (*q == '<' || *q == '>' || *q == '=') range = 1; q++; }
              if (range && *q == ')') { char in[120]; size_t k = (size_t)(q - p - 1); if (k >= sizeof in) return 0; memcpy(in, p + 1, k); in[k] = 0; int f = range_feature(in, vw, vh); any = 1; if (alt) { orf = orf || f; alt = 0; } else if (!f) ok = 0; p = q + 1; continue; } }
            char name[40], val[80]; size_t v = 0; p = word(p + 1, name, sizeof name); p = ws(p);
            if (*p == ':') { p = ws(p + 1); int depth = 0; while (*p && (*p != ')' || depth > 0)) { if (*p == '(') depth++; else if (*p == ')') depth--; if (v + 1 < sizeof val && (depth > 0 || !isspace((unsigned char)*p))) val[v++] = (char)tolower((unsigned char)*p); p++; } }
            val[v] = 0; if (*p != ')') return 0; p++; any = 1; int f = feature(name, val, vw, vh); if (f < 0) return 0; if (alt) { orf = orf || f; alt = 0; } else if (!f) ok = 0;
            continue;
        }
        p = word(p, w, sizeof w); if (!*w) return 0;
        if (!strcmp(w, "not")) neg = 1;
        else if (!strcmp(w, "or")) { if (ok) orf = 1; ok = 1; alt = 1; }
        else if (strcmp(w, "only") && strcmp(w, "and")) { if (any) return 0; any = 1; if (strcmp(w, "all") && strcmp(w, "screen")) ok = 0; }
    }
    if (orf) ok = 1;
    return any ? ok != neg : 0;
}
int cs_media_matches(const char *q, int vw, int vh) {
    if (!q) return 0; if (!*ws(q)) return 1;
    while (*q) {
        size_t n = strcspn(q, ","); char buf[256];
        if (n < sizeof buf) { memcpy(buf, q, n); buf[n] = 0; if (one(buf, vw, vh)) return 1; }
        q += n; if (*q == ',') q++;
    }
    return 0;
}
