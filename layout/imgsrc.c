#include "lbox.h"
#include "../style/media.h"
#include "../style/style.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

static double slot_width(const char *sizes, int vw, int vh) {
    while (sizes && *sizes) {
        while (space(*sizes) || *sizes == ',') sizes++;
        const char *end = sizes; int depth = 0; while (*end && (depth || *end != ',')) { depth += *end == '(' ? 1 : *end == ')' ? -1 : 0; end++; }
        const char *len = end; while (len > sizes && space(len[-1])) len--; const char *stop = len; while (len > sizes && !space(len[-1])) len--;
        char cond[256] = ""; if (len > sizes) snprintf(cond, sizeof cond, "%.*s", (int)(len - sizes), sizes);
        if (stop > len && (!cond[0] || cs_media_matches(cond, vw, vh))) {
            char *unit; double v = strtod(len, &unit);
            if (unit > len && !strncasecmp(unit, "vw", 2)) return v * vw / 100;
            if (unit > len && !strncasecmp(unit, "px", 2)) return v;
            if (unit > len && (!strncasecmp(unit, "em", 2) || !strncasecmp(unit, "rem", 3))) return v * 16;
        }
        sizes = end;
    }
    return vw;
}
static int pick(const char *set, double slot, const char *fallback, char *buf, size_t cap) {
    const char *best = 0; size_t blen = 0; double bv = 0; int has_w = 0, has_1 = 0;
    for (const char *s = set; *s;) {
        while (space(*s) || *s == ',') s++; if (!*s) break;
        const char *u = s; while (*s && !space(*s)) s++; size_t ul = (size_t)(s - u); int closed = 0;
        while (ul && u[ul - 1] == ',') ul--, closed = 1;
        double v = 1; char kind = 'x';
        if (!closed) { while (space(*s)) s++; if (*s && *s != ',') { char *e; double n = strtod(s, &e); if (e > s && (*e == 'x' || *e == 'w')) { v = n; kind = *e; } } while (*s && *s != ',') s++; }
        if (kind == 'w') { v /= slot > 1 ? slot : 1; has_w = 1; } if (kind == 'x' && v == 1) has_1 = 1;
        if (!ul || v <= 0) continue;
        if (!best || (bv < 1 ? v > bv : v >= 1 && v < bv)) { best = u; blen = ul; bv = v; }
    }
    if (fallback && *fallback && !has_w && !has_1 && (!best || bv < 1 || bv > 1)) { snprintf(buf, cap, "%s", fallback); return 1; }
    if (!best || blen >= cap) return 0;
    memcpy(buf, best, blen); buf[blen] = 0; return 1;
}
static int decodable(const char *type) {
    if (!type || !*type) return 1;
    static const char *const t[] = { "image/png", "image/jpeg", "image/gif", "image/bmp", "image/svg+xml", "image/x-icon", "image/vnd.microsoft.icon" };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcasecmp(type, t[i])) return 1;
    return 0;
}
const char *lb_img_src(dom_document *d, uint32_t el, int vw, int vh, char *buf, size_t cap) {
    const char *src = dom_get_attribute(d, el, "src"), *set = dom_get_attribute(d, el, "srcset"), *nm; uint32_t par = dom_parent(d, el);
    if (par && dom_node_kind(d, par) == DOM_ELEMENT && (nm = dom_node_name(d, par)) && !strcasecmp(nm, "picture"))
        for (uint32_t k = dom_first_child(d, par); k && k != el; k = dom_next_sibling(d, k)) {
            if (dom_node_kind(d, k) != DOM_ELEMENT || strcasecmp(dom_node_name(d, k), "source")) continue;
            const char *ss = dom_get_attribute(d, k, "srcset"), *media = dom_get_attribute(d, k, "media");
            if (ss && decodable(dom_get_attribute(d, k, "type")) && (!media || cs_media_matches(media, vw, vh)) && pick(ss, slot_width(dom_get_attribute(d, k, "sizes"), vw, vh), 0, buf, cap)) return buf;
        }
    if (set && pick(set, slot_width(dom_get_attribute(d, el, "sizes"), vw, vh), src, buf, cap)) return buf;
    return src;
}
