#include "media.h"
#include "../paint/font.h"
#include "nest.h"
#include "cssvalues.h"
#include "style.h"
#include "props.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cs_ncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) { int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]); if (x != y) return x - y; if (!x) return 0; }
    return 0;
}
static int cs_cmp(const char *a, const char *b) {
    for (;; a++, b++) { int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b); if (x != y) return x - y; if (!x) return 0; }
}
#define strcasecmp cs_cmp
#define strncasecmp cs_ncmp

enum { T_EOF, T_IDENT, T_FUNC, T_ATKW, T_HASH, T_STR, T_NUM, T_PCT, T_DIM, T_URI, T_DELIM, T_COLON, T_SEMI, T_COMMA, T_LBRACE, T_RBRACE,
       T_LPAREN, T_RPAREN, T_LBRACK, T_RBRACK, T_WS, T_CDO, T_CDC, T_INCL, T_DASH, T_BADSTR, T_CALC };
typedef struct { int type; uint32_t s, e; double num; char delim; } tok;
typedef struct { const char *p; uint32_t n, i; int vw, vh; cs_set *set; } lex;

static int is_nmstart(int c) { return isalpha(c) || c == '_' || c >= 0x80 || c == '\\'; }
static int is_nmchar(int c) { return isalnum(c) || c == '_' || c == '-' || c >= 0x80 || c == '\\'; }
static void skip_comment(lex *l) {
    while (l->i + 1 < l->n && l->p[l->i] == '/' && l->p[l->i + 1] == '*') {
        l->i += 2; while (l->i + 1 < l->n && !(l->p[l->i] == '*' && l->p[l->i + 1] == '/')) l->i++;
        l->i = l->i + 1 < l->n ? l->i + 2 : l->n;
    }
}
static void skip_escape(lex *l) {
    if (l->i >= l->n) return;
    if (isxdigit((unsigned char)l->p[l->i])) { int k = 0; while (k < 6 && l->i < l->n && isxdigit((unsigned char)l->p[l->i])) { l->i++; k++; }
        if (l->i < l->n && (l->p[l->i] == ' ' || l->p[l->i] == '\t' || l->p[l->i] == '\n' || l->p[l->i] == '\f')) l->i++;
        else if (l->i + 1 < l->n && l->p[l->i] == '\r' && l->p[l->i + 1] == '\n') l->i += 2; }
    else l->i++;
}
static void scan_name(lex *l) {
    while (l->i < l->n && is_nmchar((unsigned char)l->p[l->i])) {
        if (l->p[l->i] == '\\') { l->i++; skip_escape(l); } else l->i++;
    }
}
static int next_tok(lex *l, tok *t) {
    skip_comment(l);
    memset(t, 0, sizeof *t); t->s = l->i;
    if (l->i >= l->n) { t->type = T_EOF; return 0; }
    unsigned char c = (unsigned char)l->p[l->i];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') {
        while (l->i < l->n && (l->p[l->i] == ' ' || l->p[l->i] == '\t' || l->p[l->i] == '\n' || l->p[l->i] == '\r' || l->p[l->i] == '\f')) l->i++;
        t->type = T_WS; t->e = l->i; return 1;
    }
    if (c == '"' || c == '\'') {
        l->i++; uint32_t st = l->i;
        while (l->i < l->n && l->p[l->i] != (char)c) {
            if (l->p[l->i] == '\n' || l->p[l->i] == '\r' || l->p[l->i] == '\f') { t->type = T_BADSTR; t->s = st; t->e = l->i; return 1; }
            if (l->p[l->i] == '\\') { l->i++; if (l->i < l->n) { if (l->p[l->i] == '\r' && l->i + 1 < l->n && l->p[l->i + 1] == '\n') l->i++; l->i++; } } else l->i++;
        }
        t->type = T_STR; t->s = st; t->e = l->i; if (l->i < l->n) l->i++; return 1;
    }
    if (c == '#') {
        if (l->i + 1 < l->n && is_nmchar((unsigned char)l->p[l->i + 1])) { l->i++; t->s = l->i; scan_name(l); t->type = T_HASH; t->e = l->i; return 1; }
        l->i++; t->type = T_DELIM; t->delim = '#'; t->e = l->i; return 1;
    }
    if (c == '@') {
        if (l->i + 1 < l->n && (is_nmstart((unsigned char)l->p[l->i + 1]) || (l->p[l->i + 1] == '-' && l->i + 2 < l->n && (is_nmstart((unsigned char)l->p[l->i + 2]) || l->p[l->i + 2] == '-')))) { l->i++; t->s = l->i; scan_name(l); t->type = T_ATKW; t->e = l->i; return 1; }
        l->i++; t->type = T_DELIM; t->delim = '@'; t->e = l->i; return 1;
    }
    if (isdigit(c) || (c == '.' && l->i + 1 < l->n && isdigit((unsigned char)l->p[l->i + 1])) ||
        ((c == '+' || c == '-') && l->i + 1 < l->n && (isdigit((unsigned char)l->p[l->i + 1]) || (l->p[l->i + 1] == '.' && l->i + 2 < l->n && isdigit((unsigned char)l->p[l->i + 2]))))) {
        char *end; t->num = strtod(l->p + l->i, &end);
        uint32_t ne = (uint32_t)(end - l->p); if (ne > l->n) ne = l->n; l->i = ne;
        if (l->i < l->n && (is_nmstart((unsigned char)l->p[l->i]) || (l->p[l->i] == '-' && l->i + 1 < l->n && is_nmstart((unsigned char)l->p[l->i + 1])))) {
            t->s = l->i; scan_name(l); t->type = T_DIM; t->e = l->i; return 1;
        }
        if (l->i < l->n && l->p[l->i] == '%') { l->i++; t->type = T_PCT; t->e = l->i; return 1; }
        t->type = T_NUM; t->e = l->i; return 1;
    }
    if (is_nmstart(c) || (c == '-' && l->i + 1 < l->n && (is_nmstart((unsigned char)l->p[l->i + 1]) || l->p[l->i + 1] == '-'))) {
        if (c == '-' && l->i + 2 < l->n && l->p[l->i + 1] == '-' && l->p[l->i + 2] == '>') { l->i += 3; t->type = T_CDC; t->e = l->i; return 1; }
        scan_name(l); t->e = l->i;
        if (l->i < l->n && l->p[l->i] == '(') {
            l->i++;
            if (t->e - t->s == 3 && !strncasecmp(l->p + t->s, "url", 3)) {
                uint32_t save = l->i;
                while (l->i < l->n && isspace((unsigned char)l->p[l->i])) l->i++;
                if (l->i < l->n && l->p[l->i] != '"' && l->p[l->i] != '\'') {
                    uint32_t st = l->i;
                    while (l->i < l->n && l->p[l->i] != ')') { if (l->p[l->i] == '\\') l->i++; l->i++; }
                    uint32_t en = l->i > l->n ? l->n : l->i; while (en > st && isspace((unsigned char)l->p[en - 1])) en--;
                    t->s = st; t->e = en; t->type = T_URI; if (l->i < l->n) l->i++; return 1;
                }
                l->i = save;
            }
            t->type = T_FUNC; return 1;
        }
        t->type = T_IDENT; return 1;
    }
    l->i++; t->e = l->i;
    switch (c) {
    case ':': t->type = T_COLON; break; case ';': t->type = T_SEMI; break; case ',': t->type = T_COMMA; break;
    case '{': t->type = T_LBRACE; break; case '}': t->type = T_RBRACE; break; case '(': t->type = T_LPAREN; break; case ')': t->type = T_RPAREN; break;
    case '[': t->type = T_LBRACK; break; case ']': t->type = T_RBRACK; break;
    case '<': if (l->i + 2 < l->n && !strncmp(l->p + l->i, "!--", 3)) { l->i += 3; t->type = T_CDO; t->e = l->i; break; } t->type = T_DELIM; t->delim = '<'; break;
    case '~': if (l->i < l->n && l->p[l->i] == '=') { l->i++; t->type = T_INCL; t->e = l->i; break; } t->type = T_DELIM; t->delim = '~'; break;
    case '|': if (l->i < l->n && l->p[l->i] == '=') { l->i++; t->type = T_DASH; t->e = l->i; break; } t->type = T_DELIM; t->delim = '|'; break;
    default: t->type = T_DELIM; t->delim = (char)c; break;
    }
    return 1;
}
static void put_utf8(char *b, uint32_t *k, uint32_t cp, uint32_t max) {
    if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000)) cp = 0xfffd;
    char t[4]; int n;
    if (cp < 0x80) { t[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { t[0] = (char)(0xc0 | cp >> 6); t[1] = (char)(0x80 | (cp & 63)); n = 2; }
    else if (cp < 0x10000) { t[0] = (char)(0xe0 | cp >> 12); t[1] = (char)(0x80 | ((cp >> 6) & 63)); t[2] = (char)(0x80 | (cp & 63)); n = 3; }
    else { t[0] = (char)(0xf0 | cp >> 18); t[1] = (char)(0x80 | ((cp >> 12) & 63)); t[2] = (char)(0x80 | ((cp >> 6) & 63)); t[3] = (char)(0x80 | (cp & 63)); n = 4; }
    for (int i = 0; i < n && *k + 1 < max; i++) b[(*k)++] = t[i];
}
static uint32_t tok_str(const lex *l, const tok *t, char *buf, uint32_t max, int is_string) {
    uint32_t k = 0;
    for (uint32_t i = t->s; i < t->e && k + 1 < max;) {
        char c = l->p[i];
        if (c == '\\' && i + 1 < t->e) {
            i++;
            if (isxdigit((unsigned char)l->p[i])) {
                uint32_t cp = 0; int d = 0; while (d < 6 && i < t->e && isxdigit((unsigned char)l->p[i])) { char h = l->p[i]; cp = cp * 16 + (uint32_t)(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10)); i++; d++; }
                if (i < t->e && (l->p[i] == ' ' || l->p[i] == '\t' || l->p[i] == '\n' || l->p[i] == '\f')) i++;
                put_utf8(buf, &k, cp, max);
            } else if (is_string && (l->p[i] == '\n' || l->p[i] == '\f')) i++;
            else if (is_string && l->p[i] == '\r') { i++; if (i < t->e && l->p[i] == '\n') i++; }
            else buf[k++] = l->p[i++];
        } else { buf[k++] = c; i++; }
    }
    buf[k] = 0; return k;
}

uint32_t cs_extra_add(cs_set *s, const char *str, uint32_t len) {
    if (!s->extra.len) strbuf_append(&s->extra, "", 1);
    uint32_t off = s->extra.len;
    strbuf_append(&s->extra, str, len); strbuf_append(&s->extra, "", 1);
    return off;
}
const char *cs_extra(const cs_set *s, uint32_t off) { return off && off < s->extra.len ? (const char *)s->extra.data + off : ""; }

void cs_init(cs_set *s) {
    memset(s, 0, sizeof *s);
    s->alias_h.keys.tag = s->alias_r.keys.tag = MEM_STYLE;
    vec_init(&s->rules, MEM_STYLE); vec_init(&s->decls, MEM_STYLE); vec_init(&s->comps, MEM_STYLE); vec_init(&s->attrs, MEM_STYLE); vec_init(&s->pseudos, MEM_STYLE); vec_init(&s->subs, MEM_STYLE); vec_init(&s->layers, MEM_STYLE); vec_init(&s->vlayers, MEM_STYLE); vec_init(&s->vents, MEM_STYLE); vec_init(&s->exps, MEM_STYLE); vec_init(&s->xdecls, MEM_STYLE); strbuf_init(&s->varpool, MEM_STYLE); s->layermap.keys.tag = s->expmap.keys.tag = MEM_STYLE; vec_init(&s->pecand, MEM_STYLE);
    strbuf_init(&s->extra, MEM_STYLE);
    vec_init(&s->b_tag, MEM_STYLE); vec_init(&s->b_id, MEM_STYLE); vec_init(&s->b_cls, MEM_STYLE); vec_init(&s->b_all, MEM_STYLE); vec_init(&s->pe_rules, MEM_STYLE);
    vec_init(&s->styles, MEM_STYLE); vec_init(&s->node_style, MEM_STYLE); vec_init(&s->scr, MEM_STYLE);
    strbuf_append(&s->extra, "", 1);
}
uint32_t cs_scope_share(cs_set *s, uint32_t root, uint64_t h) {
    uint32_t c = cs_map_get(&s->alias_h, &h, 8);
    if (!c) { cs_map_put(&s->alias_h, &h, 8, root); return 0; }
    if (c != root) cs_map_put(&s->alias_r, &root, 4, c);
    return c != root ? c : 0;
}
uint32_t cs_canon_scope(const cs_set *s, uint32_t root) {
    if (!root || !s->alias_r.n) return root;
    uint32_t c = cs_map_get(&s->alias_r, &root, 4); return c ? c : root;
}
void cs_mark_parsed(cs_set *s) { s->extra_mark = s->extra.len; }
void cs_reset_computed(cs_set *s) {
    cs_styles_free(s); vec_free(&s->node_style, 4); vec_free(&s->scr, 16);
    if (s->stab) mem_region_free(MEM_STYLE, s->stab, (size_t)s->stab_cap * 4);
    s->stab = 0; s->stab_cap = 0;
    cs_var_free(s); vec_init(&s->vlayers, MEM_STYLE); vec_init(&s->vents, MEM_STYLE); vec_init(&s->exps, MEM_STYLE); vec_init(&s->xdecls, MEM_STYLE); strbuf_init(&s->varpool, MEM_STYLE);
    memset(&s->layermap, 0, sizeof s->layermap); memset(&s->expmap, 0, sizeof s->expmap); s->layermap.keys.tag = s->expmap.keys.tag = MEM_STYLE;
    if (s->extra_mark) strbuf_truncate(&s->extra, s->extra_mark);
    s->bound = 0; s->root_font = 0;
}
void cs_free(cs_set *s) {
    vec_free(&s->rules, sizeof(crule)); vec_free(&s->decls, sizeof(cdecl_t)); vec_free(&s->comps, sizeof(scomp)); vec_free(&s->attrs, sizeof(sattr)); vec_free(&s->pseudos, sizeof(spseudo)); vec_free(&s->subs, sizeof(crule)); vec_free(&s->layers, 4); vec_free(&s->frames, 12); cs_var_free(s);
    strbuf_free(&s->extra); free(s->intern); vec_free(&s->b_tag, 8); vec_free(&s->b_id, 8); vec_free(&s->b_cls, 8); vec_free(&s->b_all, 4); vec_free(&s->pe_rules, 4); vec_free(&s->pecand, 4);
    for (int i = 0; i < s->nfaces; i++) free(s->faces[i].url);
    cs_map_free(&s->alias_h); cs_map_free(&s->alias_r);
    free(s->faces); cs_styles_free(s); vec_free(&s->node_style, 4); vec_free(&s->scr, 16);
    if (s->stab) mem_region_free(MEM_STYLE, s->stab, (size_t)s->stab_cap * 4);
    memset(s, 0, sizeof *s);
}

typedef struct { int type; double num; uint32_t s, e; char delim; } vtok;
#define MAXV 96
typedef struct { vtok v[MAXV]; int n; const lex *l; } vlist;

static int ident_is(const vlist *vl, const vtok *t, const char *kw) {
    if (t->type != T_IDENT) return 0;
    size_t n = strlen(kw); if (t->e - t->s != n) return 0;
    return !strncasecmp(vl->l->p + t->s, kw, n);
}
static int kw_lookup(const vlist *vl, const vtok *t, const char *const *names) {
    if (t->type != T_IDENT) return -1;
    for (int i = 0; names[i]; i++) if (ident_is(vl, t, names[i])) return i;
    return -1;
}
static int unit_of(const vlist *vl, const vtok *t) {
    static const char *const u[] = { "px", "em", "ex", "pt", "pc", "in", "cm", "mm", "rem", "vw", "vh", "vmin", "vmax", 0 };
    char b[16]; uint32_t n = t->e - t->s; if (n >= sizeof b) return -1;
    for (uint32_t i = 0; i < n; i++) b[i] = (char)tolower((unsigned char)vl->l->p[t->s + i]); b[n] = 0;
    for (int i = 0; u[i]; i++) if (!strcmp(b, u[i])) return i;
    return -1;
}
static int parse_len(const vlist *vl, const vtok *t, int allow_pct, int allow_unitless_zero, int32_t *a, int32_t *b) {
    if (t->type == T_NUM && t->num == 0 && allow_unitless_zero) { *a = 0; *b = UN_PX; return 1; }
    if (t->type == T_PCT && allow_pct) { *a = len_clamp64(llround(t->num * 64)); *b = UN_PCT; return 1; }
    if (t->type == T_NUM && !allow_unitless_zero) return 0;
    if (t->type == T_CALC) {
        char x[512]; uint32_t n = t->e - t->s; int pct = 0; if (n >= sizeof x || !vl->l->set) return 0; memcpy(x, vl->l->p + t->s, n); x[n] = 0;
        if (!cs_calc_valid(x, &pct) || (pct && !allow_pct)) return 0;
        *a = (int32_t)cs_extra_add(vl->l->set, x, n); *b = UN_CALC; return 1;
    }
    if (t->type != T_DIM) return 0;
    int u = unit_of(vl, t); if (u < 0) return 0;
    double px = 0;
    switch (u) {
    case 0: px = t->num; break;
    case 1: *a = len_clamp64(llround(t->num * 4096)); *b = UN_EM; return 1;
    case 2: *a = len_clamp64(llround(t->num * 4096)); *b = UN_EX; return 1;
    case 3: px = t->num * 96.0 / 72.0; break;
    case 4: px = t->num * 16.0; break;
    case 5: px = t->num * 96.0; break;
    case 6: px = t->num * 96.0 / 2.54; break;
    case 7: px = t->num * 96.0 / 25.4; break;
    case 8: *a = len_clamp64(llround(t->num * 4096)); *b = UN_REM; return 1;
    default: { double vw = vl->l->vw > 0 ? vl->l->vw : 800, vh = vl->l->vh > 0 ? vl->l->vh : 600;
        px = t->num / 100.0 * (u == 9 ? vw : u == 10 ? vh : u == 11 ? (vw < vh ? vw : vh) : (vw > vh ? vw : vh)); break; }
    }
    *a = len_clamp64(llround(px * 64 * cs_zoom)); *b = UN_PX; return 1;
}
static const struct { const char *n; uint32_t c; } color_names[] = {
 {"aliceblue",0xf0f8ff},{"antiquewhite",0xfaebd7},{"aqua",0x00ffff},{"aquamarine",0x7fffd4},{"azure",0xf0ffff},{"beige",0xf5f5dc},{"bisque",0xffe4c4},
 {"black",0x000000},{"blanchedalmond",0xffebcd},{"blue",0x0000ff},{"blueviolet",0x8a2be2},{"brown",0xa52a2a},{"burlywood",0xdeb887},{"cadetblue",0x5f9ea0},
 {"chartreuse",0x7fff00},{"chocolate",0xd2691e},{"coral",0xff7f50},{"cornflowerblue",0x6495ed},{"cornsilk",0xfff8dc},{"crimson",0xdc143c},{"cyan",0x00ffff},
 {"darkblue",0x00008b},{"darkcyan",0x008b8b},{"darkgoldenrod",0xb8860b},{"darkgray",0xa9a9a9},{"darkgreen",0x006400},{"darkgrey",0xa9a9a9},{"darkkhaki",0xbdb76b},
 {"darkmagenta",0x8b008b},{"darkolivegreen",0x556b2f},{"darkorange",0xff8c00},{"darkorchid",0x9932cc},{"darkred",0x8b0000},{"darksalmon",0xe9967a},
 {"darkseagreen",0x8fbc8f},{"darkslateblue",0x483d8b},{"darkslategray",0x2f4f4f},{"darkslategrey",0x2f4f4f},{"darkturquoise",0x00ced1},{"darkviolet",0x9400d3},
 {"deeppink",0xff1493},{"deepskyblue",0x00bfff},{"dimgray",0x696969},{"dimgrey",0x696969},{"dodgerblue",0x1e90ff},{"firebrick",0xb22222},{"floralwhite",0xfffaf0},
 {"forestgreen",0x228b22},{"fuchsia",0xff00ff},{"gainsboro",0xdcdcdc},{"ghostwhite",0xf8f8ff},{"gold",0xffd700},{"goldenrod",0xdaa520},{"gray",0x808080},
 {"green",0x008000},{"greenyellow",0xadff2f},{"grey",0x808080},{"honeydew",0xf0fff0},{"hotpink",0xff69b4},{"indianred",0xcd5c5c},{"indigo",0x4b0082},
 {"ivory",0xfffff0},{"khaki",0xf0e68c},{"lavender",0xe6e6fa},{"lavenderblush",0xfff0f5},{"lawngreen",0x7cfc00},{"lemonchiffon",0xfffacd},{"lightblue",0xadd8e6},
 {"lightcoral",0xf08080},{"lightcyan",0xe0ffff},{"lightgoldenrodyellow",0xfafad2},{"lightgray",0xd3d3d3},{"lightgreen",0x90ee90},{"lightgrey",0xd3d3d3},
 {"lightpink",0xffb6c1},{"lightsalmon",0xffa07a},{"lightseagreen",0x20b2aa},{"lightskyblue",0x87cefa},{"lightslategray",0x778899},{"lightslategrey",0x778899},
 {"lightsteelblue",0xb0c4de},{"lightyellow",0xffffe0},{"lime",0x00ff00},{"limegreen",0x32cd32},{"linen",0xfaf0e6},{"magenta",0xff00ff},{"maroon",0x800000},
 {"mediumaquamarine",0x66cdaa},{"mediumblue",0x0000cd},{"mediumorchid",0xba55d3},{"mediumpurple",0x9370db},{"mediumseagreen",0x3cb371},{"mediumslateblue",0x7b68ee},
 {"mediumspringgreen",0x00fa9a},{"mediumturquoise",0x48d1cc},{"mediumvioletred",0xc71585},{"midnightblue",0x191970},{"mintcream",0xf5fffa},{"mistyrose",0xffe4e1},
 {"moccasin",0xffe4b5},{"navajowhite",0xffdead},{"navy",0x000080},{"oldlace",0xfdf5e6},{"olive",0x808000},{"olivedrab",0x6b8e23},{"orange",0xffa500},
 {"orangered",0xff4500},{"orchid",0xda70d6},{"palegoldenrod",0xeee8aa},{"palegreen",0x98fb98},{"paleturquoise",0xafeeee},{"palevioletred",0xdb7093},
 {"papayawhip",0xffefd5},{"peachpuff",0xffdab9},{"peru",0xcd853f},{"pink",0xffc0cb},{"plum",0xdda0dd},{"powderblue",0xb0e0e6},{"purple",0x800080},
 {"red",0xff0000},{"rosybrown",0xbc8f8f},{"royalblue",0x4169e1},{"saddlebrown",0x8b4513},{"salmon",0xfa8072},{"sandybrown",0xf4a460},{"seagreen",0x2e8b57},
 {"seashell",0xfff5ee},{"sienna",0xa0522d},{"silver",0xc0c0c0},{"skyblue",0x87ceeb},{"slateblue",0x6a5acd},{"slategray",0x708090},{"slategrey",0x708090},
 {"snow",0xfffafa},{"springgreen",0x00ff7f},{"steelblue",0x4682b4},{"tan",0xd2b48c},{"teal",0x008080},{"thistle",0xd8bfd8},{"tomato",0xff6347},
 {"turquoise",0x40e0d0},{"violet",0xee82ee},{"wheat",0xf5deb3},{"white",0xffffff},{"whitesmoke",0xf5f5f5},{"yellow",0xffff00},{"yellowgreen",0x9acd32} };
static int name_color(const char *s, size_t n, uint32_t *argb) {
    int lo = 0, hi = (int)(sizeof color_names / sizeof *color_names) - 1;
    char b[24]; if (n >= sizeof b) return 0;
    for (size_t i = 0; i < n; i++) b[i] = (char)tolower((unsigned char)s[i]); b[n] = 0;
    while (lo <= hi) { int m = (lo + hi) / 2, c = strcmp(b, color_names[m].n); if (!c) { *argb = 0xff000000u | color_names[m].c; return 1; } if (c < 0) hi = m - 1; else lo = m + 1; }
    return 0;
}
static double srgb_enc(double v) { if (!(v > 0)) return 0; double r = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - 0.055; return r > 1 ? 1 : r; }
static uint32_t pack(double r, double g, double b, double a) { if (!(a > 0)) a = 0; if (a > 1) a = 1; return (uint32_t)lround(a * 255) << 24 | (uint32_t)lround(r * 255) << 16 | (uint32_t)lround(g * 255) << 8 | (uint32_t)lround(b * 255); }
static void lin_to(uint32_t *argb, double r, double g, double b, double a) { *argb = pack(srgb_enc(r), srgb_enc(g), srgb_enc(b), a); }
static int color_nums(const char *p, double *v, int *pct) {
    int k = 0; v[3] = 1; pct[3] = 0;
    while (k < 4) {
        while (*p == ' ' || *p == ',' || *p == '/') p++; if (*p == ')' || !*p) break;
        char *e; pct[k] = 0;
        if (!strncasecmp(p, "none", 4)) { v[k] = 0; p += 4; k++; continue; }
        v[k] = strtod(p, &e); if (e == p) return 0; p = e; if (*p == '%') { pct[k] = 1; p++; } else if (!strncasecmp(p, "deg", 3)) p += 3; else if (!strncasecmp(p, "turn", 4)) { v[k] *= 360; p += 4; } k++;
    }
    return k;
}
static const char *color_part(const char *p, char *out, size_t cap) {
    int d = 0; size_t n = 0; while (*p == ' ') p++;
    for (; *p; p++) { if (*p == '(') d++; else if (*p == ')') { if (!d) break; d--; } else if (*p == ',' && !d) break; if (n + 1 < cap) out[n++] = *p; }
    while (n && out[n - 1] == ' ') n--; out[n] = 0; return *p == ',' ? p + 1 : 0;
}
static int color4(const char *str, uint32_t *argb, int depth) {
    const char *o = strchr(str, '('); if (!o) return 0; size_t fl = (size_t)(o - str); const char *p = o + 1; double v[4]; int pct[4];
#define IS(n) (fl == sizeof n - 1 && !strncasecmp(str, n, sizeof n - 1))
    if (IS("light-dark")) { char a[160]; color_part(p, a, sizeof a); return (int)cs_parse_color(a, argb); }
    if (IS("color-mix")) {
        if (depth > 3) return 0; char space[64], a[2][160]; const char *q = color_part(p, space, sizeof space); if (!q) return 0; q = color_part(q, a[0], sizeof a[0]); if (!q) return 0; color_part(q, a[1], sizeof a[1]);
        double w[2] = { -1, -1 }; uint32_t c[2];
        for (int i = 0; i < 2; i++) {
            size_t n = strlen(a[i]);
            if (n && a[i][n - 1] == '%') { size_t k = n - 1; while (k && a[i][k - 1] != ' ') k--; w[i] = atof(a[i] + k) / 100; while (k && a[i][k - 1] == ' ') k--; a[i][k] = 0; }
            else if (isdigit((unsigned char)a[i][0])) { char *e; w[i] = strtod(a[i], &e) / 100; if (*e == '%') e++; memmove(a[i], e, strlen(e) + 1); }
            char *s = a[i]; while (*s == ' ') s++; if (!cs_parse_color(s, &c[i])) return 0;
        }
        if (w[0] < 0 && w[1] < 0) w[0] = w[1] = .5; else if (w[0] < 0) w[0] = 1 - w[1]; else if (w[1] < 0) w[1] = 1 - w[0];
        double sum = w[0] + w[1]; if (!(sum > 0)) return 0; double t = w[1] / sum, mul = sum < 1 ? sum : 1;
        double a0 = (c[0] >> 24) / 255.0, a1 = (c[1] >> 24) / 255.0, al = a0 * (1 - t) + a1 * t, ch[3];
        for (int k = 0; k < 3; k++) { double x = ((c[0] >> (16 - 8 * k)) & 255) / 255.0, y = ((c[1] >> (16 - 8 * k)) & 255) / 255.0; ch[k] = al > 0 ? (x * a0 * (1 - t) + y * a1 * t) / al : 0; }
        *argb = pack(ch[0], ch[1], ch[2], al * mul); return 1;
    }
    if (IS("color")) {
        while (*p == ' ') p++; const char *sp = p; while (*p && *p != ' ') p++; int linear = !strncasecmp(sp, "srgb-linear", 11);
        if (color_nums(p, v, pct) < 3) return 0; for (int k = 0; k < 4; k++) if (pct[k]) v[k] /= 100;
        if (linear) lin_to(argb, v[0], v[1], v[2], v[3]); else *argb = pack(v[0] < 0 ? 0 : v[0] > 1 ? 1 : v[0], v[1] < 0 ? 0 : v[1] > 1 ? 1 : v[1], v[2] < 0 ? 0 : v[2] > 1 ? 1 : v[2], v[3]); return 1;
    }
    if (color_nums(p, v, pct) < 3) return 0; double al = pct[3] ? v[3] / 100 : v[3];
    if (IS("hwb")) {
        double h = fmod(v[0], 360); if (h < 0) h += 360; double w = v[1] / 100, bk = v[2] / 100, c[3];
        if (w + bk >= 1) c[0] = c[1] = c[2] = w / (w + bk);
        else for (int q = 0; q < 3; q++) { double kk = fmod((q == 0 ? 0 : q == 1 ? 8 : 4) + h / 30, 12), x = kk - 3 < 9 - kk ? kk - 3 : 9 - kk; x = x > 1 ? 1 : x < -1 ? -1 : x; c[q] = (.5 - .5 * x) * (1 - w - bk) + w; }
        *argb = pack(c[0], c[1], c[2], al); return 1;
    }
    int ok = IS("oklab") || IS("oklch"), polar = IS("lch") || IS("oklch"); if (!ok && !IS("lab") && !IS("lch")) return 0;
    double L = v[0], A = v[1], B = v[2];
    if (ok) { if (pct[0]) L /= 100; if (pct[1]) A *= .004; if (pct[2] && !polar) B *= .004; }
    else { if (pct[1]) A *= polar ? 1.5 : 1.25; if (pct[2] && !polar) B *= 1.25; }
    if (polar) { double h = v[2] * 3.14159265358979 / 180, C = A; A = C * cos(h); B = C * sin(h); }
    if (ok) {
        double l = L + .3963377774 * A + .2158037573 * B, m = L - .1055613458 * A - .0638541728 * B, s = L - .0894841775 * A - 1.2914855480 * B; l *= l * l; m *= m * m; s *= s * s;
        lin_to(argb, 4.0767416621 * l - 3.3077115913 * m + .2309699292 * s, -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s, -.0041960863 * l - .7034186147 * m + 1.7076147010 * s, al);
    } else {
        double fy = (L + 16) / 116, fx = fy + A / 500, fz = fy - B / 200, e = 216.0 / 24389, k = 24389.0 / 27;
        double X = .9642956764 * (fx * fx * fx > e ? fx * fx * fx : (116 * fx - 16) / k), Y = L > k * e ? fy * fy * fy : L / k, Z = .8251046025 * (fz * fz * fz > e ? fz * fz * fz : (116 * fz - 16) / k);
        lin_to(argb, 3.1341359569 * X - 1.6173863321 * Y - .4906619460 * Z, -.9787955 * X + 1.9162544 * Y + .0334427 * Z, .0719553 * X - .2289768 * Y + 1.4053852 * Z, al);
    }
    return 1;
#undef IS
}
static int mix_depth;
uint32_t cs_parse_color(const char *str, uint32_t *argb) {
    while (*str == ' ') str++;
    size_t n = strlen(str); while (n && str[n - 1] == ' ') n--;
    if (!n) return 0;
    if (str[0] == '#') {
        for (size_t i = 1; i < n; i++) if (!isxdigit((unsigned char)str[i])) return 0;
        if (n == 4) { uint32_t r = (uint32_t)strtoul((char[]){str[1], 0}, 0, 16), g = (uint32_t)strtoul((char[]){str[2], 0}, 0, 16), b = (uint32_t)strtoul((char[]){str[3], 0}, 0, 16);
            *argb = 0xff000000u | (r * 17) << 16 | (g * 17) << 8 | (b * 17); return 1; }
        if (n == 7) { char t[8]; memcpy(t, str + 1, 6); t[6] = 0; *argb = 0xff000000u | (uint32_t)strtoul(t, 0, 16); return 1; }
        if (n == 5 || n == 9) { char t[9]; memcpy(t, str + 1, n - 1); t[n - 1] = 0; uint32_t v = (uint32_t)strtoul(t, 0, 16);
            if (n == 5) *argb = (v & 15) * 17u << 24 | ((v >> 12) & 15) * 17u << 16 | ((v >> 8) & 15) * 17u << 8 | ((v >> 4) & 15) * 17u; else *argb = (v & 255u) << 24 | v >> 8; return 1; }
        return 0;
    }
    int hsl = !strncasecmp(str, "hsl(", 4) || !strncasecmp(str, "hsla(", 5);
    if (hsl || !strncasecmp(str, "rgb(", 4) || !strncasecmp(str, "rgba(", 5)) {
        double v[4] = { 0, 0, 0, 1 }; int pct[4] = { 0, 0, 0, 0 }, k = 0; const char *p = strchr(str, '(') + 1;
        while (k < 4) {
            while (*p == ' ' || *p == ',' || *p == '/') p++;
            if (*p == ')' || !*p) break;
            char *e; v[k] = strtod(p, &e); if (e == p) return 0; p = e; if (*p == '%') { pct[k] = 1; p++; } else if (!strncasecmp(p, "deg", 3)) p += 3; k++;
        }
        if (k < 3 || *p != ')') return 0;
        if (hsl && strchr(str, ',') && (!pct[1] || !pct[2])) return 0;
        double al = pct[3] ? v[3] / 100.0 : v[3]; if (!(al >= 0)) al = 0; if (al > 1) al = 1;
        double c[3];
        if (hsl) {
            double h = fmod(v[0], 360.0); if (!(h > -360 && h < 360)) h = 0; if (h < 0) h += 360; double sa = v[1] / 100.0, li = v[2] / 100.0;
            sa = sa < 0 ? 0 : sa > 1 ? 1 : sa; li = li < 0 ? 0 : li > 1 ? 1 : li;
            for (int q = 0; q < 3; q++) { double kk = fmod((q == 0 ? 0 : q == 1 ? 8 : 4) + h / 30.0, 12.0), m = sa * (li < 1 - li ? li : 1 - li), x = kk - 3 < 9 - kk ? kk - 3 : 9 - kk; x = x > 1 ? 1 : x < -1 ? -1 : x; c[q] = (li - m * x) * 255.0; }
        } else for (int q = 0; q < 3; q++) c[q] = pct[q] ? v[q] * 255.0 / 100.0 : v[q];
        for (int q = 0; q < 3; q++) { if (!(c[q] >= 0)) c[q] = 0; if (c[q] > 255) c[q] = 255; }
        *argb = (uint32_t)lround(al * 255) << 24 | (uint32_t)lround(c[0]) << 16 | (uint32_t)lround(c[1]) << 8 | (uint32_t)lround(c[2]); return 1;
    }
    if (n == 11 && !strncasecmp(str, "transparent", 11)) { *argb = 0; return 1; }
    if (str[n - 1] == ')' && strchr(str, '(')) { if (mix_depth > 3) return 0; mix_depth++; int r = color4(str, argb, mix_depth); mix_depth--; return (uint32_t)r; }
    return name_color(str, n, argb);
}
int cs_legacy_color(const char *in, uint32_t *argb) {
    while (*in == ' ' || *in == '\t' || *in == '\n') in++;
    size_t n = strlen(in); while (n && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\n')) n--;
    if (!n) return 0;
    if (n == 11 && !strncasecmp(in, "transparent", 11)) return 0;
    if (name_color(in, n, argb)) return 1;
    if (n == 4 && in[0] == '#' && isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2]) && isxdigit((unsigned char)in[3])) {
        uint32_t c[3]; for (int i = 0; i < 3; i++) { char h = in[1 + i]; c[i] = (uint32_t)(isdigit((unsigned char)h) ? h - '0' : tolower((unsigned char)h) - 'a' + 10) * 17; }
        *argb = 0xff000000u | c[0] << 16 | c[1] << 8 | c[2]; return 1;
    }
    char s[512]; size_t k = 0;
    for (size_t i = 0; i < n && k + 4 < sizeof s; i++) { if ((unsigned char)in[i] >= 0x80) { s[k++] = '0'; s[k++] = '0'; } else s[k++] = in[i]; }
    s[k] = 0; const char *p = s; if (*p == '#') p++;
    char h[512]; size_t hl = 0;
    for (; *p; p++) h[hl++] = isxdigit((unsigned char)*p) ? *p : '0';
    while (hl == 0 || hl % 3) h[hl++] = '0';
    size_t len = hl / 3; char c3[3][512];
    for (int i = 0; i < 3; i++) { memcpy(c3[i], h + i * len, len); c3[i][len] = 0; }
    if (len > 8) { for (int i = 0; i < 3; i++) memmove(c3[i], c3[i] + (len - 8), 9); len = 8; }
    while (len > 2 && c3[0][0] == '0' && c3[1][0] == '0' && c3[2][0] == '0') { for (int i = 0; i < 3; i++) memmove(c3[i], c3[i] + 1, len); len--; }
    uint32_t rgb[3];
    for (int i = 0; i < 3; i++) { char t[3] = { c3[i][0], len > 1 ? c3[i][1] : 0, 0 }; rgb[i] = (uint32_t)strtoul(t, 0, 16); if (len == 1) rgb[i] = (uint32_t)strtoul((char[]){c3[i][0], 0}, 0, 16); }
    *argb = 0xff000000u | rgb[0] << 16 | rgb[1] << 8 | rgb[2]; return 1;
}
static int parse_color_tok(const vlist *vl, int *i, uint32_t *argb, int *cur) {
    const vtok *t = &vl->v[*i]; char b[64]; *cur = 0;
    if (t->type == T_HASH) { b[0] = '#'; tok tt = { 0, t->s, t->e, 0, 0 }; tok_str(vl->l, &tt, b + 1, sizeof b - 1, 0); (*i)++; if (cs_parse_color(b, argb)) return 1; return 0; }
    if (t->type == T_IDENT) { tok tt = { 0, t->s, t->e, 0, 0 }; tok_str(vl->l, &tt, b, sizeof b, 0); (*i)++;
        if (!strcasecmp(b, "currentcolor")) { *cur = 1; return 1; } if (!strcasecmp(b, "transparent")) { *argb = 0; return 1; } return name_color(b, strlen(b), argb); }
    if (t->type == T_FUNC) {
        tok tt = { 0, t->s, t->e, 0, 0 }; tok_str(vl->l, &tt, b, sizeof b, 0);
        static const char *const fns[] = { "rgb", "rgba", "hsl", "hsla", "hwb", "lab", "lch", "oklab", "oklch", "color", "color-mix", "light-dark", 0 };
        int known = 0; for (int k = 0; fns[k]; k++) if (!strcasecmp(b, fns[k])) known = 1; if (!known) return 0;
        int j = *i + 1, depth = 0; for (; j < vl->n; j++) { if (vl->v[j].type == T_FUNC || vl->v[j].type == T_LPAREN) depth++; else if (vl->v[j].type == T_RPAREN && !depth--) break; } if (j >= vl->n) return 0;
        uint32_t len = vl->v[j].e - t->s; char f[240]; if (len >= sizeof f) return 0; memcpy(f, vl->l->p + t->s, len); f[len] = 0;
        if (!cs_parse_color(f, argb)) return 0; *i = j + 1; return 1;
    }
    return 0;
}

typedef struct { cs_set *s; vec *out; int important; const char *raw; uint32_t nraw; } emit;
static void put(emit *e, int prop, int kind, int32_t a, int32_t b) {
    cdecl_t *d = vec_push(e->out, sizeof(cdecl_t)); if (!d) return;
    d->prop = (uint16_t)prop; d->important = (uint8_t)e->important; d->kind = (uint8_t)kind; d->a = a; d->b = b;
}
static uint32_t str_of(emit *e, const vlist *vl, const vtok *t, int is_str) {
    char buf[1024]; tok tt = { 0, t->s, t->e, 0, 0 }; uint32_t n = tok_str(vl->l, &tt, buf, sizeof buf, is_str);
    return cs_extra_add(e->s, buf, n);
}
#define UNIT_ENUM_PAIR(x) x
static const char *const kw_display[] = { "none", "block", "inline", "list-item", "run-in", "inline-block", "table", "inline-table", "table-row-group", "table-header-group", "table-footer-group", "table-row", "table-column-group", "table-column", "table-cell", "table-caption", "flex", "inline-flex", "grid", "inline-grid", "flow-root", "contents", 0 };
static const char *const kw_border_style[] = { "none", "hidden", "dotted", "dashed", "solid", "double", "groove", "ridge", "inset", "outset", 0 };
static const char *const kw_list_type[] = { "disc", "circle", "square", "decimal", "decimal-leading-zero", "lower-roman", "upper-roman", "lower-greek", "lower-latin", "upper-latin", "armenian", "georgian", "none", 0 };
static const char *const kw_valign[] = { "baseline", "sub", "super", "top", "text-top", "middle", "bottom", "text-bottom", 0 };
static const char *const kw_fontsize[] = { "xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", "larger", "smaller", 0 };
static const char *const kw_bwidth[] = { "thin", "medium", "thick", 0 };

static int bw_of(int idx) { return idx == 0 ? 1 : idx == 1 ? 3 : 5; }
static int parse_border_width(emit *e, const vlist *vl, int i, int prop) {
    const vtok *t = &vl->v[i]; int k = kw_lookup(vl, t, kw_bwidth); int32_t a, b;
    if (k >= 0) { put(e, prop, K_LEN, (int32_t)PX(bw_of(k)), UN_PX); return 1; }
    if (parse_len(vl, t, 0, 1, &a, &b) && a >= 0) { put(e, prop, K_LEN, a, b); return 1; }
    return 0;
}
static int single(emit *e, const vlist *vl, int i, int prop) {
    const vtok *t = &vl->v[i]; int32_t a, b; int k;
    if (ident_is(vl, t, "inherit")) { put(e, prop, K_INHERIT, 0, 0); return 1; }
    switch (prop_info[prop].kind) {
    case PK_DISPLAY: if ((k = kw_lookup(vl, t, kw_display)) >= 0) { put(e, prop, K_KW, k, 0); return 1; } return 0;
    case PK_ENUM: {
        const char *const *names = prop_info[prop].names; k = kw_lookup(vl, t, names);
        if (k >= 0) { put(e, prop, K_KW, k, 0); return 1; } return 0; }
    case PK_LEN: case PK_LEN_AUTO: case PK_LEN_NONE: case PK_LEN_POS: {
        int pk = prop_info[prop].kind;
        if (ident_is(vl, t, "auto") && (pk == PK_LEN_AUTO || pk == PK_LEN_POS)) { put(e, prop, K_AUTO, 0, 0); return 1; }
        if (ident_is(vl, t, "none") && pk == PK_LEN_NONE) { put(e, prop, K_NONE, 0, 0); return 1; }
        if (parse_len(vl, t, prop_info[prop].pct, 1, &a, &b)) { if (a < 0 && prop_info[prop].nonneg) return 0; put(e, prop, K_LEN, a, b); return 1; }
        return 0; }
    case PK_BORDER_W: return parse_border_width(e, vl, i, prop);
    case PK_COLOR: { uint32_t c; int cur, j = i;
        if ((prop == P_FILL || prop == P_STROKE) && i < vl->n) {
            static const char *const none[] = { "none", 0 }; if (kw_lookup(vl, &vl->v[i], none) == 0) { put(e, prop, K_KW, 0, 0); return 1; } }
        if (parse_color_tok(vl, &j, &c, &cur)) { if (cur) put(e, prop, K_CURRENT, 0, 0); else put(e, prop, K_COLOR, (int32_t)c, 0); return 1; } return 0; }
    case PK_BORDER_COLOR: { uint32_t c; int cur, j = i; if (parse_color_tok(vl, &j, &c, &cur)) { if (cur) put(e, prop, K_CURRENT, 0, 0); else put(e, prop, K_COLOR, (int32_t)c, 0); return 1; } return 0; }
    case PK_FONT_SIZE:
        if ((k = kw_lookup(vl, t, kw_fontsize)) >= 0) { put(e, prop, K_KW, k, 0); return 1; }
        if (parse_len(vl, t, 1, 1, &a, &b) && a >= 0) { put(e, prop, K_LEN, a, b); return 1; }
        return 0;
    case PK_FONT_WEIGHT:
        if (ident_is(vl, t, "normal")) { put(e, prop, K_NUM, 400, 0); return 1; } if (ident_is(vl, t, "bold")) { put(e, prop, K_NUM, 700, 0); return 1; }
        if (ident_is(vl, t, "bolder")) { put(e, prop, K_KW, 1, 0); return 1; } if (ident_is(vl, t, "lighter")) { put(e, prop, K_KW, 2, 0); return 1; }
        if (t->type == T_NUM && t->num >= 100 && t->num <= 900 && fmod(t->num, 100) == 0) { put(e, prop, K_NUM, (int32_t)t->num, 0); return 1; }
        return 0;
    case PK_LINE_HEIGHT:
        if (ident_is(vl, t, "normal")) { put(e, prop, K_AUTO, 0, 0); return 1; }
        if (t->type == T_NUM && t->num >= 0) { put(e, prop, K_NUM, len_clamp64(llround(t->num * 4096)), 0); return 1; }
        if (parse_len(vl, t, 1, 0, &a, &b) && a >= 0) { put(e, prop, K_LEN, a, b); return 1; }
        return 0;
    case PK_VALIGN:
        if ((k = kw_lookup(vl, t, kw_valign)) >= 0) { put(e, prop, K_KW, k, 0); return 1; }
        if (parse_len(vl, t, 1, 1, &a, &b)) { put(e, prop, K_LEN, a, b); return 1; }
        return 0;
    case PK_SPACING:
        if (ident_is(vl, t, "normal")) { put(e, prop, K_LEN, 0, UN_PX); return 1; }
        if (parse_len(vl, t, 0, 1, &a, &b)) { put(e, prop, K_LEN, a, b); return 1; }
        return 0;
    case PK_ZINDEX:
        if (ident_is(vl, t, "auto")) { put(e, prop, K_AUTO, 0, 0); return 1; }
        if (t->type == T_NUM && t->num == floor(t->num)) { put(e, prop, K_NUM, (int32_t)t->num, 0); return 1; }
        return 0;
    case PK_URL:
        if (ident_is(vl, t, "none")) { put(e, prop, K_NONE, 0, 0); return 1; }
        if (t->type == T_URI) { put(e, prop, K_URL, (int32_t)str_of(e, vl, t, 0), 0); return 1; }
        if (t->type == T_FUNC && i + 2 < vl->n && vl->v[i + 1].type == T_STR && vl->v[i + 2].type == T_RPAREN && t->e - t->s >= 3 && !strncasecmp(vl->l->p + t->s, "url", 3)) { put(e, prop, K_URL, (int32_t)str_of(e, vl, &vl->v[i + 1], 1), 0); return 1; }
        return 0;
    case PK_TEXT_INDENT: if (parse_len(vl, t, 1, 1, &a, &b)) { put(e, prop, K_LEN, a, b); return 1; } return 0;
    default: return 0;
    }
}

static int sides4(emit *e, const vlist *vl, int p0, int kindsel) {
    int cnt = vl->n; if (cnt < 1 || cnt > 4) return 0;
    emit tmp = *e; vec v; vec_init(&v, MEM_STYLE); tmp.out = &v;
    for (int i = 0; i < cnt; i++) {
        int pp = p0 + i;
        if (!single(&tmp, vl, i, p0)) { vec_free(&v, sizeof(cdecl_t)); return 0; }
        (void)pp;
    }
    cdecl_t *ds = (cdecl_t *)v.data; int idx[4];
    switch (cnt) { case 1: idx[0] = idx[1] = idx[2] = idx[3] = 0; break; case 2: idx[0] = idx[2] = 0; idx[1] = idx[3] = 1; break;
    case 3: idx[0] = 0; idx[1] = idx[3] = 1; idx[2] = 2; break; default: idx[0] = 0; idx[1] = 1; idx[2] = 2; idx[3] = 3; }
    for (int s = 0; s < 4; s++) put(e, p0 + s, ds[idx[s]].kind, ds[idx[s]].a, ds[idx[s]].b);
    (void)kindsel; vec_free(&v, sizeof(cdecl_t)); return 1;
}
static int parse_border_part(emit *e, const vlist *vl, int from, int *w, int *st, int *col, int32_t wv[2], int32_t *sv, int32_t cv[2], int *ccur) {
    (void)e; int i = from;
    while (i < vl->n) {
        const vtok *t = &vl->v[i]; int k; int32_t a, b; uint32_t c; int cur, j = i;
        if (!*st && (k = kw_lookup(vl, t, kw_border_style)) >= 0) { *st = 1; *sv = k; i++; continue; }
        if (!*w && ((k = kw_lookup(vl, t, kw_bwidth)) >= 0)) { *w = 1; wv[0] = (int32_t)PX(bw_of(k)); wv[1] = UN_PX; i++; continue; }
        if (!*w && parse_len(vl, t, 0, 1, &a, &b) && a >= 0) { *w = 1; wv[0] = a; wv[1] = b; i++; continue; }
        if (!*col && parse_color_tok(vl, &j, &c, &cur)) { *col = 1; cv[0] = (int32_t)c; *ccur = cur; i = j; continue; }
        return 0;
    }
    return 1;
}
static int border_side(emit *e, const vlist *vl, int side ) {
    int w = 0, st = 0, col = 0, ccur = 0; int32_t wv[2] = { 0, 0 }, sv = 0, cv[2] = { 0, 0 };
    if (vl->n < 1 || !parse_border_part(e, vl, 0, &w, &st, &col, wv, &sv, cv, &ccur)) return 0;
    for (int s = 0; s < 4; s++) {
        if (side >= 0 && s != side) continue;
        put(e, P_BORDER_TOP_WIDTH + s, K_LEN, w ? wv[0] : (int32_t)PX(3), w ? wv[1] : UN_PX);
        put(e, P_BORDER_TOP_STYLE + s, K_KW, st ? sv : 0, 0);
        if (col && !ccur) put(e, P_BORDER_TOP_COLOR + s, K_COLOR, cv[0], 0); else put(e, P_BORDER_TOP_COLOR + s, K_CURRENT, 0, 0);
    }
    return 1;
}
static int font_family(emit *e, const vlist *vl, int from, int prop) {
    (void)prop;
    char acc[512]; size_t al = 0; int fam = -1, web = -1;
    int i = from; char cur[128]; size_t cl = 0;
    while (i <= vl->n) {
        if (i == vl->n || vl->v[i].type == T_COMMA) {
            while (cl && cur[cl - 1] == ' ') cl--; cur[cl] = 0;
            if (cl) {
                static const struct { const char *n; int f; } known[] = { {"serif",FF_SERIF},{"sans-serif",FF_SANS},{"monospace",FF_MONO},{"cursive",FF_CURSIVE},{"fantasy",FF_FANTASY},
                    {"times",FF_SERIF},{"times new roman",FF_SERIF},{"georgia",FF_SERIF},{"palatino",FF_SERIF},{"book antiqua",FF_SERIF},{"garamond",FF_SERIF},{"liberation serif",FF_SERIF},
                    {"arial",FF_SANS},{"helvetica",FF_SANS},{"verdana",FF_SANS},{"tahoma",FF_SANS},{"trebuchet ms",FF_SANS},{"geneva",FF_SANS},{"lucida sans",FF_SANS},{"liberation sans",FF_SANS},{"comic sans ms",FF_SANS},
                    {"courier",FF_MONO},{"courier new",FF_MONO},{"lucida console",FF_MONO},{"monaco",FF_MONO},{"fixedsys",FF_MONO},{"terminal",FF_MONO},{"liberation mono",FF_MONO},
                    {"system-ui",FF_SANS},{"ui-sans-serif",FF_SANS},{"-apple-system",FF_SANS},{"blinkmacsystemfont",FF_SANS},{"segoe ui",FF_SANS},{"roboto",FF_SANS},{"inter",FF_SANS},{"open sans",FF_SANS},{"noto sans",FF_SANS},{"lato",FF_SANS},{"ubuntu",FF_SANS},{"cantarell",FF_SANS},{"oxygen",FF_SANS},{"droid sans",FF_SANS},{"helvetica neue",FF_SANS},{"source sans pro",FF_SANS},{"dejavu sans",FF_SANS},{"ui-monospace",FF_MONO},{"menlo",FF_MONO},{"consolas",FF_MONO},{"sfmono-regular",FF_MONO},{"sf mono",FF_MONO},{"source code pro",FF_MONO},{"fira code",FF_MONO},{"jetbrains mono",FF_MONO},{"dejavu sans mono",FF_MONO},{"ui-serif",FF_SERIF},{"linux libertine",FF_SERIF},{"source serif 4",FF_SERIF},{"noto serif",FF_SERIF} };
                if (web < 0) web = strcasecmp(cur, "serif") && strcasecmp(cur, "sans-serif") && strcasecmp(cur, "monospace") && strcasecmp(cur, "cursive") && strcasecmp(cur, "fantasy") ? font_web_family(cur) : 0;
                for (size_t k = 0; k < sizeof known / sizeof *known && fam < 0; k++) if (!strcasecmp(cur, known[k].n)) fam = known[k].f;
                if (al + cl + 2 < sizeof acc) { memcpy(acc + al, cur, cl); al += cl; acc[al++] = ','; }
            }
            cl = 0; i++; continue;
        }
        const vtok *t = &vl->v[i];
        if (t->type == T_STR) { char b[128]; tok tt = { 0, t->s, t->e, 0, 0 }; uint32_t n = tok_str(vl->l, &tt, b, sizeof b, 1); if (cl && cl + 1 < sizeof cur) cur[cl++] = ' '; for (uint32_t k = 0; k < n && cl + 1 < sizeof cur; k++) cur[cl++] = b[k]; }
        else if (t->type == T_IDENT) { char b[128]; tok tt = { 0, t->s, t->e, 0, 0 }; uint32_t n = tok_str(vl->l, &tt, b, sizeof b, 0); if (cl && cl + 1 < sizeof cur) cur[cl++] = ' '; for (uint32_t k = 0; k < n && cl + 1 < sizeof cur; k++) cur[cl++] = b[k]; }
        else return 0;
        i++;
    }
    if (!al) return 0;
    acc[al - 1] = 0;
    put(e, P_FONT_FAMILY, K_KW, (fam < 0 ? FF_SERIF : fam) | (web > 0 ? web << 8 : 0), (int32_t)cs_extra_add(e->s, acc, (uint32_t)al - 1));
    return 1;
}
static int parse_content(emit *e, const vlist *vl, int from) {
    char buf[2048]; size_t k = 0;
    if (from < vl->n && (ident_is(vl, &vl->v[from], "normal") || ident_is(vl, &vl->v[from], "none"))) { put(e, P_CONTENT, ident_is(vl, &vl->v[from], "none") ? K_NONE : K_AUTO, 0, 0); return vl->n == from + 1; }
    for (int i = from; i < vl->n;) {
        const vtok *t = &vl->v[i]; char s[512]; tok tt = { 0, t->s, t->e, 0, 0 };
        if (t->type == T_STR) { uint32_t n = tok_str(vl->l, &tt, s, sizeof s, 1); if (k + n + 3 >= sizeof buf) return 0; buf[k++] = 1; memcpy(buf + k, s, n + 1); k += n + 1; i++; }
        else if (t->type == T_URI) { uint32_t n = tok_str(vl->l, &tt, s, sizeof s, 0); if (k + n + 3 >= sizeof buf) return 0; buf[k++] = 2; memcpy(buf + k, s, n + 1); k += n + 1; i++; }
        else if (t->type == T_IDENT) {
            int ty = ident_is(vl, t, "open-quote") ? 6 : ident_is(vl, t, "close-quote") ? 7 : ident_is(vl, t, "no-open-quote") ? 8 : ident_is(vl, t, "no-close-quote") ? 9 : 0;
            if (!ty) return 0; buf[k++] = (char)ty; buf[k++] = 0; i++;
        } else if (t->type == T_FUNC) {
            char fn[16]; tok_str(vl->l, &tt, fn, sizeof fn, 0); int ty = !strcasecmp(fn, "counter") ? 3 : !strcasecmp(fn, "counters") ? 4 : !strcasecmp(fn, "attr") ? 5 : 0;
            if (!ty) return 0;
            char a1[128] = "", a2[128] = "", a3[32] = ""; int j = i + 1, na = 0;
            while (j < vl->n && vl->v[j].type != T_RPAREN) {
                const vtok *x = &vl->v[j];
                if (x->type == T_COMMA) { j++; continue; }
                tok xt = { 0, x->s, x->e, 0, 0 };
                if (x->type == T_IDENT || x->type == T_STR) { char *dst = na == 0 ? a1 : na == 1 ? a2 : a3; size_t cap = na == 0 ? sizeof a1 : na == 1 ? sizeof a2 : sizeof a3; char tmp[128]; tok_str(vl->l, &xt, tmp, sizeof tmp, x->type == T_STR); snprintf(dst, cap, "%s", tmp); na++; }
                else return 0;
                j++;
            }
            if (j >= vl->n) return 0;
            char enc[400]; int el;
            if (ty == 3) el = snprintf(enc, sizeof enc, "%s%c%s", a1, 1, na > 1 ? a2 : "decimal");
            else if (ty == 4) el = snprintf(enc, sizeof enc, "%s%c%s%c%s", a1, 1, a2, 1, na > 2 ? a3 : "decimal");
            else el = snprintf(enc, sizeof enc, "%s", a1);
            if (k + (size_t)el + 3 >= sizeof buf) return 0; buf[k++] = (char)ty; memcpy(buf + k, enc, (size_t)el + 1); k += (size_t)el + 1; i = j + 1;
        } else return 0;
    }
    buf[k++] = 0; buf[k++] = 0;
    put(e, P_CONTENT, K_LIST, (int32_t)cs_extra_add(e->s, buf, (uint32_t)k), 0);
    return 1;
}
static int parse_counters(emit *e, const vlist *vl, int prop, int def) {
    char buf[512]; size_t k = 0;
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "none")) { put(e, prop, K_NONE, 0, 0); return 1; }
    for (int i = 0; i < vl->n;) {
        if (vl->v[i].type != T_IDENT) return 0;
        char nm[96]; tok tt = { 0, vl->v[i].s, vl->v[i].e, 0, 0 }; uint32_t n = tok_str(vl->l, &tt, nm, sizeof nm, 0); i++;
        int val = def;
        if (i < vl->n && vl->v[i].type == T_NUM) { val = (int)vl->v[i].num; i++; }
        if (k + n + 12 >= sizeof buf) return 0;
        memcpy(buf + k, nm, n); k += n; buf[k++] = 0; k += (size_t)snprintf(buf + k, 12, "%d", val); buf[k++] = 0;
    }
    buf[k++] = 0;
    put(e, prop, K_LIST, (int32_t)cs_extra_add(e->s, buf, (uint32_t)k), 0);
    return 1;
}
static int parse_quotes(emit *e, const vlist *vl) {
    char buf[512]; size_t k = 0;
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "none")) { put(e, P_QUOTES, K_NONE, 0, 0); return 1; }
    if (vl->n < 2 || vl->n % 2) return 0;
    for (int i = 0; i < vl->n; i++) {
        if (vl->v[i].type != T_STR) return 0; char s[64]; tok tt = { 0, vl->v[i].s, vl->v[i].e, 0, 0 }; uint32_t n = tok_str(vl->l, &tt, s, sizeof s, 1);
        if (k + n + 2 >= sizeof buf) return 0; memcpy(buf + k, s, n); k += n; buf[k++] = 0;
    }
    buf[k++] = 0; put(e, P_QUOTES, K_LIST, (int32_t)cs_extra_add(e->s, buf, (uint32_t)k), 0); return 1;
}
static int func_end(const vlist *vl, int i) {
    int depth = 0; for (int j = i; j < vl->n; j++) { int t = vl->v[j].type; if (t == T_FUNC || t == T_LPAREN) depth++; else if (t == T_RPAREN && !--depth) return j; } return -1;
}
static int grad_tok(emit *e, const vlist *vl, int *i, int32_t *img) {
    const vtok *t = &vl->v[*i]; if (t->type != T_FUNC) return 0;
    char nm[48]; tok tt = { 0, t->s, t->e, 0, 0 }; tok_str(vl->l, &tt, nm, sizeof nm, 0); if (!strstr(nm, "gradient")) return 0;
    int j = func_end(vl, *i); if (j < 0) return 0; uint32_t len = vl->v[j].e - t->s; if (len > 1500) return 0;
    *img = (int32_t)cs_extra_add(e->s, vl->l->p + t->s, len); *i = j + 1; return 1;
}
static void put_bg_size(emit *e, const vlist *vl, int *i) {
    static const char *const kw[] = { "auto", "cover", "contain", 0 };
    int32_t a, b; int k = *i < vl->n ? kw_lookup(vl, &vl->v[*i], kw) : -1;
    if (k == 1 || k == 2) { put(e, P_BG_SIZE, K_KW, k, 0); put(e, P_BG_SIZE_H, K_KW, 0, 0); (*i)++; return; }
    if (k == 0) { put(e, P_BG_SIZE, K_KW, 0, 0); (*i)++; } else if (*i < vl->n && parse_len(vl, &vl->v[*i], 1, 1, &a, &b)) { put(e, P_BG_SIZE, K_LEN, a, b); (*i)++; } else { put(e, P_BG_SIZE, K_KW, 0, 0); }
    if (*i < vl->n && kw_lookup(vl, &vl->v[*i], kw) == 0) { put(e, P_BG_SIZE_H, K_KW, 0, 0); (*i)++; }
    else if (*i < vl->n && parse_len(vl, &vl->v[*i], 1, 1, &a, &b)) { put(e, P_BG_SIZE_H, K_LEN, a, b); (*i)++; } else put(e, P_BG_SIZE_H, K_KW, 0, 0);
}
static int parse_bg_layer(emit *e, const vlist *vl) {
    int i = 0; int got_c = 0, got_i = 0, got_r = 0, got_a = 0, got_p = 0; uint32_t col = 0; int ccur = 0; int32_t img = 0; int imgnone = 0, rep = 0, att = 0;
    int32_t px[2] = { 0, UN_PCT }, py[2] = { 0, UN_PCT }; int npos = 0;
    static const char *const kwr[] = { "repeat", "repeat-x", "repeat-y", "no-repeat", 0 }, *const kwa[] = { "scroll", "fixed", 0 };
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { for (int p = P_BG_COLOR; p <= P_BG_SIZE_H; p++) put(e, p, K_INHERIT, 0, 0); return 1; }
    int szi = -1;
    while (i < vl->n) {
        const vtok *t = &vl->v[i]; int k; int32_t a, b; int j = i; uint32_t c; int cur;
        if (!got_r && (k = kw_lookup(vl, t, kwr)) >= 0) { got_r = 1; rep = k; i++; continue; }
        if (!got_a && (k = kw_lookup(vl, t, kwa)) >= 0) { got_a = 1; att = k; i++; continue; }
        if (!got_i && (ident_is(vl, t, "none"))) { got_i = 1; imgnone = 1; i++; continue; }
        if (!got_i && grad_tok(e, vl, &i, &img)) { got_i = 1; continue; }
        if (t->type == T_DELIM && t->delim == '/' && got_p) { szi = ++i; static const char *const kw[] = { "auto", "cover", "contain", 0 }; for (int n = 0; n < 2 && i < vl->n; n++) { int32_t a2, b2; if (kw_lookup(vl, &vl->v[i], kw) >= 0 || parse_len(vl, &vl->v[i], 1, 1, &a2, &b2)) i++; else break; } continue; }
        if (!got_i && t->type == T_URI) { got_i = 1; img = (int32_t)str_of(e, vl, t, 0); i++; continue; }
        if (!got_i && t->type == T_FUNC && i + 2 < vl->n && vl->v[i + 1].type == T_STR) { got_i = 1; img = (int32_t)str_of(e, vl, &vl->v[i + 1], 1); i += 3; continue; }
        if (!got_c && parse_color_tok(vl, &j, &c, &cur)) { got_c = 1; col = c; ccur = cur; i = j; continue; }
        if (!got_p) {
            static const char *const kwx[] = { "left", "center", "right", 0 }, *const kwy[] = { "top", "center", "bottom", 0 };
            int32_t v1[2], v2[2]; int hx = 0, hy = 0, c1 = -1, c2 = -1; int used = 0;
            int kx = kw_lookup(vl, t, kwx), ky = kw_lookup(vl, t, kwy);
            if (kx >= 0 || ky >= 0 || parse_len(vl, t, 1, 1, &a, &b)) {
                int n1 = 0;
                if (kx >= 0 && ky == 0 + 0 && 0) {}
                if (kx >= 0 && !(ky >= 0 && kx == 1)) { hx = 1; v1[0] = kx == 0 ? 0 : kx == 1 ? 50 * 64 : 100 * 64; v1[1] = UN_PCT; c1 = 0; n1 = 1; }
                else if (ky >= 0 && !(kx >= 0)) { hy = 1; v2[0] = ky == 0 ? 0 : ky == 1 ? 50 * 64 : 100 * 64; v2[1] = UN_PCT; c2 = 0; n1 = 1; }
                else if (kx == 1 && ky == 1) {  hx = 1; v1[0] = 50 * 64; v1[1] = UN_PCT; c1 = 0; n1 = 1; }
                else { hx = 1; v1[0] = a; v1[1] = b; c1 = 0; n1 = 1; }
                used = n1; i++;
                if (i < vl->n) {
                    const vtok *u = &vl->v[i]; int kx2 = kw_lookup(vl, u, kwx), ky2 = kw_lookup(vl, u, kwy); int32_t a2, b2;
                    if (hx && !hy && (ky2 >= 0 || (kx2 == 1))) { hy = 1; v2[0] = ky2 == 0 ? 0 : ky2 == 1 || kx2 == 1 ? 50 * 64 : 100 * 64; v2[1] = UN_PCT; i++; }
                    else if (hy && !hx && kx2 >= 0) { hx = 1; v1[0] = kx2 == 0 ? 0 : kx2 == 1 ? 50 * 64 : 100 * 64; v1[1] = UN_PCT; i++; }
                    else if (hx && !hy && kx2 < 0 && parse_len(vl, u, 1, 1, &a2, &b2)) { hy = 1; v2[0] = a2; v2[1] = b2; i++; }
                    else if (hy && !hx && parse_len(vl, u, 1, 1, &a2, &b2)) { hx = 1; v1[0] = a2; v1[1] = b2; i++; }
                }
                (void)c1; (void)c2; (void)used;
                if (hx) { px[0] = v1[0]; px[1] = v1[1]; } else { px[0] = 50 * 64; px[1] = UN_PCT; }
                if (hy) { py[0] = v2[0]; py[1] = v2[1]; } else { py[0] = hx ? 50 * 64 : 0; py[1] = UN_PCT; }
                if (hx && !hy) { py[0] = 50 * 64; }
                got_p = 1; npos = 2; continue;
            }
        }
        return 0;
    }
    (void)npos;
    if (got_c && !ccur) put(e, P_BG_COLOR, K_COLOR, (int32_t)col, 0); else if (got_c) put(e, P_BG_COLOR, K_CURRENT, 0, 0); else put(e, P_BG_COLOR, K_COLOR, 0, 0);
    if (got_i && !imgnone) put(e, P_BG_IMAGE, K_URL, img, 0); else put(e, P_BG_IMAGE, K_NONE, 0, 0);
    put(e, P_BG_REPEAT, K_KW, got_r ? rep : 0, 0); put(e, P_BG_ATTACH, K_KW, got_a ? att : 0, 0); put(e, P_BG_CLIP, K_KW, 0, 0);
    put(e, P_BG_POS_X, K_LEN, got_p ? px[0] : 0, got_p ? px[1] : UN_PCT); put(e, P_BG_POS_Y, K_LEN, got_p ? py[0] : 0, got_p ? py[1] : UN_PCT);
    { int k = szi >= 0 ? szi : vl->n; put_bg_size(e, vl, &k); }
    return 1;
}
static int bg_layers(const vlist *vl, int *start, int max) {
    int n = 0, depth = 0; start[n++] = 0;
    for (int i = 0; i < vl->n; i++) { int t = vl->v[i].type; if (t == T_FUNC || t == T_LPAREN) depth++; else if (t == T_RPAREN) depth--; else if (t == T_COMMA && !depth && n < max) start[n++] = i + 1; }
    start[n] = vl->n + 1; return n;
}
static int layer_has_image(const vlist *vl, int a, int b) {
    for (int i = a; i < b; i++) { const vtok *t = &vl->v[i]; if (t->type == T_URI) return 1; if (t->type == T_FUNC) { char nm[48]; tok tt = { 0, t->s, t->e, 0, 0 }; tok_str(vl->l, &tt, nm, sizeof nm, 0); if (!strcasecmp(nm, "url")) return 1; if (strstr(nm, "gradient")) return 2; } }
    return 0;
}
static void sub_list(const vlist *vl, int a, int b, vlist *out) { out->l = vl->l; out->n = b - a; memcpy(out->v, vl->v + a, (size_t)(b - a) * sizeof *out->v); }
static int parse_background(emit *e, const vlist *vl) {
    int start[18], n = bg_layers(vl, start, 16); if (n == 1) return parse_bg_layer(e, vl);
    int pick = -1; for (int k = 0; k < n; k++) { int h = layer_has_image(vl, start[k], start[k + 1] - 1); if (h == 1) { pick = k; break; } if (h && pick < 0) pick = k; }
    if (pick < 0) pick = n - 1;
    vlist one; sub_list(vl, start[pick], start[pick + 1] - 1, &one); if (!parse_bg_layer(e, &one)) return 0;
    if (pick != n - 1) {
        sub_list(vl, start[n - 1], vl->n, &one);
        for (int i = 0; i < one.n; i++) { uint32_t c; int cur, j = i; if (one.v[i].type == T_FUNC && layer_has_image(&one, i, i + 1)) { int q = func_end(&one, i); if (q < 0) break; i = q; continue; }
            if (parse_color_tok(&one, &j, &c, &cur)) { put(e, P_BG_COLOR, cur ? K_CURRENT : K_COLOR, cur ? 0 : (int32_t)c, 0); break; } }
    }
    return 1;
}
static int parse_bg_image(emit *e, const vlist *vl) {
    int start[18], n = bg_layers(vl, start, 16);
    for (int k = 0; k < n; k++) {
        int i = start[k]; if (i >= vl->n) break; const vtok *t = &vl->v[i]; int32_t img; if (layer_has_image(vl, i, start[k + 1] - 1) == 2) { int u = 0; for (int q = k + 1; q < n; q++) if (layer_has_image(vl, start[q], start[q + 1] - 1) == 1) u = 1; if (u) continue; }
        if (t->type == T_URI) { put(e, P_BG_IMAGE, K_URL, (int32_t)str_of(e, vl, t, 0), 0); return 1; }
        if (t->type == T_FUNC && i + 2 < vl->n && vl->v[i + 1].type == T_STR && vl->v[i + 2].type == T_RPAREN && !strncasecmp(vl->l->p + t->s, "url", 3)) { put(e, P_BG_IMAGE, K_URL, (int32_t)str_of(e, vl, &vl->v[i + 1], 1), 0); return 1; }
        int j = i; if (grad_tok(e, vl, &j, &img)) { put(e, P_BG_IMAGE, K_URL, img, 0); return 1; }
    }
    if (n >= 1 && vl->n >= 1 && ident_is(vl, &vl->v[0], "none")) { put(e, P_BG_IMAGE, K_NONE, 0, 0); return 1; }
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, P_BG_IMAGE, K_INHERIT, 0, 0); return 1; }
    return 0;
}
static int parse_list_style(emit *e, const vlist *vl) {
    int ty = -1, pos = -1, img = 0, imgnone = 0, gi = 0; int32_t io = 0;
    static const char *const kwp[] = { "outside", "inside", 0 };
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, P_LIST_TYPE, K_INHERIT, 0, 0); put(e, P_LIST_POS, K_INHERIT, 0, 0); put(e, P_LIST_IMAGE, K_INHERIT, 0, 0); return 1; }
    for (int i = 0; i < vl->n; i++) {
        const vtok *t = &vl->v[i]; int k;
        if (ident_is(vl, t, "none")) { if (ty < 0) ty = LS_NONE; else imgnone = 1; gi = 1; continue; }
        if (ty < 0 && (k = kw_lookup(vl, t, kw_list_type)) >= 0) { ty = k; continue; }
        if (pos < 0 && (k = kw_lookup(vl, t, kwp)) >= 0) { pos = k; continue; }
        if (!img && t->type == T_URI) { img = 1; io = (int32_t)str_of(e, vl, t, 0); continue; }
        return 0;
    }
    (void)gi; (void)imgnone;
    put(e, P_LIST_TYPE, K_KW, ty < 0 ? LS_DISC : ty, 0); put(e, P_LIST_POS, K_KW, pos < 0 ? 0 : pos, 0);
    if (img) put(e, P_LIST_IMAGE, K_URL, io, 0); else put(e, P_LIST_IMAGE, K_NONE, 0, 0);
    return 1;
}
static int parse_font(emit *e, const vlist *vl) {
    int i = 0; int st = -1, va = -1, wt = -1;
    static const char *const kws[] = { "normal", "italic", "oblique", 0 }, *const kwv[] = { "normal", "small-caps", 0 };
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { for (int p = P_FONT_STYLE; p <= P_FONT_FAMILY; p++) put(e, p, K_INHERIT, 0, 0); put(e, P_LINE_HEIGHT, K_INHERIT, 0, 0); return 1; }
    if (vl->n == 1 && (ident_is(vl, &vl->v[0], "caption") || ident_is(vl, &vl->v[0], "icon") || ident_is(vl, &vl->v[0], "menu") || ident_is(vl, &vl->v[0], "message-box") || ident_is(vl, &vl->v[0], "small-caption") || ident_is(vl, &vl->v[0], "status-bar"))) {
        put(e, P_FONT_SIZE, K_LEN, (int32_t)PX(13), UN_PX); put(e, P_FONT_FAMILY, K_KW, FF_SANS, 0); return 1; }
    for (; i < vl->n; i++) {
        const vtok *t = &vl->v[i]; int k;
        if (ident_is(vl, t, "normal")) continue;
        if (st < 0 && (k = kw_lookup(vl, t, kws)) > 0) { st = k; continue; }
        if (va < 0 && (k = kw_lookup(vl, t, kwv)) > 0) { va = 1; continue; }
        if (wt < 0) { if (ident_is(vl, t, "bold")) { wt = 700; continue; } if (ident_is(vl, t, "bolder")) { wt = -2; continue; } if (ident_is(vl, t, "lighter")) { wt = -3; continue; }
            if (t->type == T_NUM && t->num >= 100 && t->num <= 900 && fmod(t->num, 100) == 0) { wt = (int)t->num; continue; } }
        break;
    }
    if (i >= vl->n) return 0;
    emit tmp = *e; vec v; vec_init(&v, MEM_STYLE); tmp.out = &v;
    int ok = single(&tmp, vl, i, P_FONT_SIZE); i++;
    int32_t lh_a = 0, lh_b = 0; int lh_kind = K_AUTO, has_lh = 0;
    if (ok && i < vl->n && vl->v[i].type == T_DELIM && vl->v[i].delim == '/') {
        i++; vec v2; vec_init(&v2, MEM_STYLE); tmp.out = &v2;
        if (i >= vl->n || !single(&tmp, vl, i, P_LINE_HEIGHT)) ok = 0; else { cdecl_t *d = (cdecl_t *)v2.data; lh_kind = d->kind; lh_a = d->a; lh_b = d->b; has_lh = 1; }
        vec_free(&v2, sizeof(cdecl_t)); i++;
    }
    if (!ok) { vec_free(&v, sizeof(cdecl_t)); return 0; }
    vlist rest; memcpy(&rest, vl, sizeof rest); rest.n = vl->n - i;
    if (rest.n <= 0 || rest.n > MAXV) { vec_free(&v, sizeof(cdecl_t)); return 0; }
    memmove(rest.v, vl->v + i, (size_t)rest.n * sizeof(vtok));
    cdecl_t *sz = (cdecl_t *)v.data;
    if (!font_family(e, &rest, 0, P_FONT_FAMILY)) { vec_free(&v, sizeof(cdecl_t)); return 0; }
    put(e, P_FONT_SIZE, sz->kind, sz->a, sz->b);
    put(e, P_FONT_STYLE, K_KW, st < 0 ? 0 : st, 0); put(e, P_FONT_VARIANT, K_KW, va < 0 ? 0 : va, 0);
    if (wt == -2) put(e, P_FONT_WEIGHT, K_KW, 1, 0); else if (wt == -3) put(e, P_FONT_WEIGHT, K_KW, 2, 0); else put(e, P_FONT_WEIGHT, K_NUM, wt < 0 ? 400 : wt, 0);
    if (has_lh) put(e, P_LINE_HEIGHT, lh_kind, lh_a, lh_b); else put(e, P_LINE_HEIGHT, K_AUTO, 0, 0);
    vec_free(&v, sizeof(cdecl_t)); return 1;
}
static int parse_text_decoration(emit *e, const vlist *vl) {
    static const char *const styles[] = { "solid", "double", "dotted", "dashed", "wavy", 0 };
    int bits = 0, style = 0, cur = 0, have_c = 0; uint32_t col = 0; int32_t ta = 0, tb = 0;
    for (int i = 0; i < vl->n; i++) {
        const vtok *t = &vl->v[i]; int k, j = i, cc; uint32_t c; int32_t a, b;
        if (ident_is(vl, t, "underline")) bits |= TD_UNDERLINE; else if (ident_is(vl, t, "overline")) bits |= TD_OVERLINE;
        else if (ident_is(vl, t, "line-through")) bits |= TD_LINE_THROUGH; else if (ident_is(vl, t, "blink")) bits |= TD_BLINK;
        else if (ident_is(vl, t, "none") || ident_is(vl, t, "auto") || ident_is(vl, t, "from-font")) continue;
        else if ((k = kw_lookup(vl, t, styles)) >= 0) style = k;
        else if (parse_len(vl, t, 1, 1, &a, &b)) { ta = a; tb = b; }
        else if (parse_color_tok(vl, &j, &c, &cc)) { col = c; cur = cc; have_c = 1; i = j - 1; }
        else return 0;
    }
    if (!vl->n) return 0;
    put(e, P_TEXT_DECORATION, K_NUM, bits, 0); put(e, P_TD_STYLE, K_KW, style, 0);
    if (have_c && !cur) put(e, P_TD_COLOR, K_COLOR, (int32_t)col, 0); else put(e, P_TD_COLOR, K_CURRENT, 0, 0);
    put(e, P_TD_THICK, K_LEN, ta, tb); return 1;
}
static int parse_clip(emit *e, const vlist *vl) {
    if (vl->n == 1 && ident_is(vl, &vl->v[0], "auto")) { put(e, P_CLIP, K_AUTO, 0, 0); return 1; }
    if (vl->n < 5 || vl->v[0].type != T_FUNC) return 0;
    int32_t v[4]; int k = 0, j = 1;
    while (k < 4 && j < vl->n) {
        int32_t a, b; if (vl->v[j].type == T_COMMA) { j++; continue; }
        if (ident_is(vl, &vl->v[j], "auto")) { v[k++] = (int32_t)0x80000000; j++; continue; }
        if (!parse_len(vl, &vl->v[j], 0, 1, &a, &b) || b != UN_PX) return 0; v[k++] = a; j++;
    }
    if (k != 4) return 0;
    char buf[16]; memcpy(buf, v, 16); put(e, P_CLIP, K_LIST, (int32_t)cs_extra_add(e->s, buf, 16), 0); return 1;
}
static int parse_cursor(emit *e, const vlist *vl) {
    static const char *const kc[] = { "auto", "default", "pointer", "text", "wait", "crosshair", "move", "help", "none", "progress", "not-allowed", "grab", "grabbing", "col-resize", "row-resize", "n-resize", "e-resize", "s-resize", "w-resize", "ne-resize", "nw-resize", "se-resize", "sw-resize", "ew-resize", "ns-resize", "zoom-in", "zoom-out", "context-menu", "cell", "copy", "alias", "no-drop", "all-scroll", "vertical-text", "nesw-resize", "nwse-resize", 0 };
    for (int i = 0; i < vl->n; i++) { int k = kw_lookup(vl, &vl->v[i], kc); if (k >= 0) { put(e, P_CURSOR, K_KW, k, 0); return 1; } }
    return 0;
}

#include "cssflex.h"

int cs_property_support(const char *name) { int p = prop_lookup(name); return p < 0 ? 0 : p == P_IGNORED ? 2 : 1; }
static int declare(emit *e, const char *name, vlist *vl) {
    int prop = prop_lookup(name);
    if (prop < 0 || vl->n < 1) return 0;
    { int r = declare_flex(e, prop, vl); if (r >= 0) return r; }
    if (prop == P_POSITION && vl->n == 1 && (tok_is(vl, 0, "sticky") || tok_is(vl, 0, "-webkit-sticky"))) { put(e, prop, K_KW, POS_STICKY, 0); return 1; }
    switch (prop) {
    case P_MARGIN: return sides4(e, vl, P_MARGIN_TOP, 0);
    case P_PADDING: return sides4(e, vl, P_PADDING_TOP, 0);
    case P_BORDER_WIDTH: return sides4(e, vl, P_BORDER_TOP_WIDTH, 0);
    case P_BORDER_STYLE: return sides4(e, vl, P_BORDER_TOP_STYLE, 0);
    case P_BORDER_COLOR_SH: return sides4(e, vl, P_BORDER_TOP_COLOR, 0);
    case P_BORDER: if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { for (int p = P_BORDER_TOP_WIDTH; p <= P_BORDER_LEFT_COLOR; p++) put(e, p, K_INHERIT, 0, 0); return 1; } return border_side(e, vl, -1);
    case P_BORDER_TOP_SH: return border_side(e, vl, 0);
    case P_BORDER_RIGHT_SH: return border_side(e, vl, 1);
    case P_BORDER_BOTTOM_SH: return border_side(e, vl, 2);
    case P_BORDER_LEFT_SH: return border_side(e, vl, 3);
    case P_OUTLINE: {
        int w = 0, st = 0, col = 0, ccur = 0; int32_t wv[2] = { 0, 0 }, sv = 0, cv[2] = { 0, 0 };
        if (!parse_border_part(e, vl, 0, &w, &st, &col, wv, &sv, cv, &ccur)) return 0;
        put(e, P_OUTLINE_WIDTH, K_LEN, w ? wv[0] : (int32_t)PX(3), w ? wv[1] : UN_PX); put(e, P_OUTLINE_STYLE, K_KW, st ? sv : 0, 0);
        if (col && !ccur) put(e, P_OUTLINE_COLOR, K_COLOR, cv[0], 0); else put(e, P_OUTLINE_COLOR, K_CURRENT, 0, 0); return 1; }
    case P_BACKGROUND: return parse_background(e, vl);
    case P_FONT: return parse_font(e, vl);
    case P_FONT_FAMILY: if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, prop, K_INHERIT, 0, 0); return 1; } return font_family(e, vl, 0, prop);
    case P_LIST_STYLE: return parse_list_style(e, vl);
    case P_TEXT_DECORATION: if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, prop, K_INHERIT, 0, 0); return 1; } return parse_text_decoration(e, vl);
    case P_CONTENT: return parse_content(e, vl, 0);
    case P_COUNTER_RESET: return parse_counters(e, vl, prop, 0);
    case P_COUNTER_INC: return parse_counters(e, vl, prop, 1);
    case P_QUOTES: if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, prop, K_INHERIT, 0, 0); return 1; } return parse_quotes(e, vl);
    case P_CLIP: return parse_clip(e, vl);
    case P_CURSOR: return parse_cursor(e, vl);
    case P_BG_IMAGE: return parse_bg_image(e, vl);
    case P_BG_SIZE: { if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, P_BG_SIZE, K_INHERIT, 0, 0); put(e, P_BG_SIZE_H, K_INHERIT, 0, 0); return 1; }
        int i = 0; put_bg_size(e, vl, &i); return i > 0 && (i >= vl->n || vl->v[i].type == T_COMMA); }
    case P_TD_THICK: case P_UL_OFFSET: { int32_t a, b; if (vl->n != 1) return 0;
        if (ident_is(vl, &vl->v[0], "auto") || ident_is(vl, &vl->v[0], "from-font")) { put(e, prop, K_LEN, 0, 0); return 1; }
        if (ident_is(vl, &vl->v[0], "inherit")) { put(e, prop, K_INHERIT, 0, 0); return 1; }
        if (!parse_len(vl, &vl->v[0], 1, 1, &a, &b)) return 0; put(e, prop, K_LEN, a, b); return 1; }
    case P_OBJECT_POSITION: {
        vec tv; vec_init(&tv, MEM_STYLE); emit te = *e; te.out = &tv; int ok = parse_background(&te, vl);
        if (ok) for (uint32_t k = 0; k < tv.len; k++) { cdecl_t *d = (cdecl_t *)tv.data + k; if (d->prop == P_BG_POS_X) put(e, P_OBJPOS_X, d->kind, d->a, d->b); if (d->prop == P_BG_POS_Y) put(e, P_OBJPOS_Y, d->kind, d->a, d->b); }
        vec_free(&tv, sizeof(cdecl_t)); return ok; }
    case P_BG_POS: {
        vec tv; vec_init(&tv, MEM_STYLE); emit te = *e; te.out = &tv; int ok = parse_background(&te, vl);
        if (ok) for (uint32_t k = 0; k < tv.len; k++) { cdecl_t *d = (cdecl_t *)tv.data + k; if (d->prop == P_BG_POS_X || d->prop == P_BG_POS_Y) put(e, d->prop, d->kind, d->a, d->b); }
        vec_free(&tv, sizeof(cdecl_t)); return ok; }
    case P_BORDER_SPACING: {
        int32_t a, b, a2, b2;
        if (vl->n == 1 && ident_is(vl, &vl->v[0], "inherit")) { put(e, P_SPACING_H, K_INHERIT, 0, 0); put(e, P_SPACING_V, K_INHERIT, 0, 0); return 1; }
        if (vl->n < 1 || vl->n > 2 || !parse_len(vl, &vl->v[0], 0, 1, &a, &b) || a < 0) return 0;
        if (vl->n == 2) { if (!parse_len(vl, &vl->v[1], 0, 1, &a2, &b2) || a2 < 0) return 0; } else { a2 = a; b2 = b; }
        put(e, P_SPACING_H, K_LEN, a, b); put(e, P_SPACING_V, K_LEN, a2, b2); return 1; }
    case P_IGNORED: return 1;
    default: break;
    }
    if (vl->n > 1 && (prop_info[prop].kind == PK_COLOR || prop_info[prop].kind == PK_BORDER_COLOR)) {
        uint32_t c; int cur, j = 0;
        if (parse_color_tok(vl, &j, &c, &cur) && j == vl->n) { put(e, prop, K_COLOR, (int32_t)c, 0); return 1; }
        return 0;
    }
    if (vl->n != 1 && !(vl->n == 3 && prop_info[prop].kind == PK_URL && vl->v[0].type == T_FUNC)) return 0;
    return single(e, vl, 0, prop);
}

static void parse_block(cs_set *s, lex *l, vec *out, int stop_at_rbrace) {
    for (;;) {
        tok t;
        do { if (!next_tok(l, &t)) return; } while (t.type == T_WS || t.type == T_SEMI);
        if (t.type == T_RBRACE) { if (stop_at_rbrace) return; continue; }
        int ok = 0; char name[160] = ""; vlist vl; vl.n = 0; vl.l = l; uint32_t raw_s = 0, raw_e = 0; int has_var = 0, custom = 0;
        int bad = 0;
        if (t.type == T_IDENT) {
            tok_str(l, &t, name, sizeof name, 0);
            custom = name[0] == '-' && name[1] == '-';
            tok c; do { next_tok(l, &c); } while (c.type == T_WS);
            if (c.type == T_COLON) ok = 1; else { bad = 1; if (c.type == T_SEMI || c.type == T_EOF) { if (c.type == T_EOF) return; continue; } if (c.type == T_RBRACE && stop_at_rbrace) return; t = c; }
        } else bad = 1;
        int depth = 0; int important = 0; int overflow = 0; int pending_bang = 0;
        for (;;) {
            tok v;
            uint32_t at = l->i;
            if (bad && !ok) { v = t; ok = -1; } else { if (!next_tok(l, &v)) break; }
            if (v.type == T_EOF) break;
            if (depth == 0 && v.type == T_SEMI) break;
            if (depth == 0 && v.type == T_RBRACE) { if (stop_at_rbrace) { l->i = v.s; } break; }
            if (ok == 1 && !bad && v.type != T_WS) {
                if (v.type == T_DELIM && v.delim == '!' && depth == 0) pending_bang = 1;
                else if (!pending_bang) { if (!raw_e) raw_s = at; raw_e = l->i; }
                if (v.type == T_FUNC) {
                    char fn[24]; tok_str(l, &v, fn, sizeof fn, 0); const char *f = !strncasecmp(fn, "-webkit-", 8) ? fn + 8 : !strncasecmp(fn, "-moz-", 5) ? fn + 5 : fn;
                    if (!strcasecmp(f, "var")) has_var = 1;
                    else if (!custom && (!strcasecmp(f, "calc") || !strcasecmp(f, "min") || !strcasecmp(f, "max") || !strcasecmp(f, "clamp"))) {
                        int d = 1; tok x; while (d > 0 && next_tok(l, &x) && x.type != T_EOF) { if (x.type == T_FUNC) { char g[8]; tok_str(l, &x, g, sizeof g, 0); if (!strcasecmp(g, "var")) has_var = 1; d++; } else if (x.type == T_LPAREN) d++; else if (x.type == T_RPAREN) d--; }
                        raw_e = l->i; if (vl.n < MAXV) { vtok *y = &vl.v[vl.n++]; y->type = T_CALC; y->num = 0; y->s = at; y->e = l->i; y->delim = 0; } else overflow = 1;
                        continue;
                    }
                }
            }
            if (v.type == T_LBRACE || v.type == T_LPAREN || v.type == T_LBRACK || v.type == T_FUNC) {
                depth++;
                if (v.type == T_FUNC || v.type == T_LPAREN) {  }
            } else if (v.type == T_RBRACE || v.type == T_RPAREN || v.type == T_RBRACK) { if (depth > 0) depth--; }
            if (v.type == T_WS) continue;
            if (ok == 1 && !bad) {
                if (v.type == T_DELIM && v.delim == '!') { pending_bang = 1; continue; }
                if (pending_bang && v.type == T_IDENT) { char b[16]; tok_str(l, &v, b, sizeof b, 0); if (!strcasecmp(b, "important")) { important = 1; pending_bang = 0; continue; } bad = 1; continue; }
                if (v.type == T_LBRACE || v.type == T_RBRACE || v.type == T_ATKW || v.type == T_BADSTR || v.type == T_CDO || v.type == T_CDC) bad = 1;
                if (vl.n >= MAXV) { overflow = 1; if (custom || has_var) overflow = 2; continue; }
                vtok *x = &vl.v[vl.n++]; x->type = v.type; x->num = v.num; x->s = v.s; x->e = v.e; x->delim = v.delim;
            }
        }
        if (ok == 1 && custom && !bad && raw_e >= raw_s) {
            emit e = { s, out, important, l->p + raw_s, raw_e > raw_s ? raw_e - raw_s : 0 }; uint32_t n = raw_e > raw_s ? raw_e - raw_s : 0;
            put(&e, P_X_CUSTOM, K_LIST, (int32_t)cs_extra_add(s, name, (uint32_t)strlen(name)), (int32_t)cs_extra_add(s, l->p + raw_s, n));
        } else if (ok == 1 && !bad && has_var) {
            if (prop_lookup(name) >= 0 && raw_e > raw_s) { emit e = { s, out, important, l->p + raw_s, raw_e > raw_s ? raw_e - raw_s : 0 }; put(&e, P_X_PENDING, K_LIST, (int32_t)cs_extra_add(s, name, (uint32_t)strlen(name)), (int32_t)cs_extra_add(s, l->p + raw_s, raw_e - raw_s)); }
        } else if (ok == 1 && !bad && !overflow && vl.n > 0) {
            emit e = { s, out, important, l->p + raw_s, raw_e > raw_s ? raw_e - raw_s : 0 };
            size_t before = out->len; (void)before;
            vec tmp; vec_init(&tmp, MEM_STYLE); emit et = { s, &tmp, important, e.raw, e.nraw };
            if (declare(&et, name, &vl)) { for (uint32_t k = 0; k < tmp.len; k++) { cdecl_t *d = vec_push(out, sizeof(cdecl_t)); if (d) *d = ((cdecl_t *)tmp.data)[k]; } }
            vec_free(&tmp, sizeof(cdecl_t)); (void)e;
        }
        if (l->i >= l->n) return;
    }
}
int cs_parse_declarations(cs_set *s, const char *src, uint32_t len, vec *out) {
    char *z = malloc((size_t)len + 1); if (!z) return 0; memcpy(z, src, len); z[len] = 0;
    lex l = { z, len, 0, s->vw, s->vh, s }; parse_block(s, &l, out, 0); free(z); return 1;
}

typedef struct { vec comps; vec attrs; int pseudo_elem; int bad; uint32_t spec; } selbuf;
static uint32_t extra_str(cs_set *s, const lex *l, const tok *t, int is_str) { char b[512]; uint32_t n = tok_str(l, t, b, sizeof b, is_str); return cs_extra_add(s, b, n); }

static void skip_parens(lex *l, tok x) { int d = 1; while (x.type != T_EOF) { if (x.type == T_FUNC || x.type == T_LPAREN) d++; else if (x.type == T_RPAREN && !--d) return; if (!next_tok(l, &x)) return; } }
static int add_cond(cs_set *s, scomp *c, spseudo p) {
    if (c->nps && c->ps + c->nps != s->pseudos.len) { uint32_t from = c->ps; c->ps = s->pseudos.len; for (uint32_t i = 0; i < c->nps; i++) { spseudo t = *(spseudo *)vec_at(&s->pseudos, sizeof(spseudo), from + i); spseudo *q = vec_push(&s->pseudos, sizeof(spseudo)); if (!q) return 0; *q = t; } }
    if (!c->nps) c->ps = s->pseudos.len; spseudo *q = vec_push(&s->pseudos, sizeof(spseudo)); if (!q) return 0; *q = p; c->nps++; return 1; }
static int parse_nth(const char *src, int32_t *a, int32_t *b) {
    char t[64]; size_t n = 0; for (; *src; src++) if (!isspace((unsigned char)*src)) { if (n + 1 >= sizeof t) return 0; t[n++] = (char)tolower((unsigned char)*src); } t[n] = 0;
    if (!strcmp(t, "odd")) { *a = 2; *b = 1; return 1; } if (!strcmp(t, "even")) { *a = 2; *b = 0; return 1; }
    char *np = strchr(t, 'n'), *e;
    if (!np) { long v = strtol(t, &e, 10); if (e == t || *e) return 0; *a = 0; *b = (int32_t)v; return 1; }
    *np = 0; if (!*t || !strcmp(t, "+")) *a = 1; else if (!strcmp(t, "-")) *a = -1; else { long v = strtol(t, &e, 10); if (*e) return 0; *a = (int32_t)v; }
    if (!np[1]) { *b = 0; return 1; } if (np[1] != '+' && np[1] != '-') return 0; long v = strtol(np + 1, &e, 10); if (e == np + 1 || *e) return 0; *b = (int32_t)v; return 1;
}
static int simple_pseudo(const char *nm, spseudo *p) {
    static const struct { const char *n; uint8_t kind, flags; int32_t a, b; } t[] = {
        { "last-child", SP_NTH, 1, 0, 1 }, { "first-of-type", SP_NTH, 2, 0, 1 }, { "last-of-type", SP_NTH, 3, 0, 1 }, { "only-child", SP_ONLY, 0, 0, 0 }, { "only-of-type", SP_ONLY, 2, 0, 0 },
        { "root", SP_ROOT, 0, 0, 0 }, { "empty", SP_EMPTY, 0, 0, 0 }, { "checked", SP_CHECKED, 0, 0, 0 }, { "disabled", SP_DISABLED, 0, 0, 0 }, { "enabled", SP_ENABLED, 0, 0, 0 },
        { "target", SP_NEVER, 0, 0, 0 } };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcasecmp(nm, t[i].n)) { p->kind = t[i].kind; p->flags = t[i].flags; p->a = t[i].a; p->b = t[i].b; return 1; }
    return 0;
}
static int parse_selector(cs_set *s, lex *l, vec *comps_out, vec *attrs_out, int *pseudo_elem, uint32_t *spec, int *terminator);
static int parse_sel_args(cs_set *s, lex *l, int rel, int forgiving, int *first_out, int *n_out, uint32_t *spec_out) {
    static int depth;
    uint32_t i = l->i, start = l->i; int d = 0; uint32_t cut[64]; int nc = 0;
    for (; i < l->n; i++) {
        char c = l->p[i];
        if (c == '"' || c == '\'') { for (i++; i < l->n && l->p[i] != c; i++) if (l->p[i] == '\\') i++; continue; }
        if (c == '\\') { i++; continue; }
        if (c == '(' || c == '[') d++; else if (c == ']') d--; else if (c == ')') { if (!d) break; d--; } else if (c == ',' && !d && nc < 63) cut[nc++] = i; else if (c == '{') return 0;
    }
    if (i >= l->n) { l->i = l->n; return 0; }
    l->i = i + 1; cut[nc++] = i;
    if (depth >= 4) return 0;
    crule rules[64]; int got = 0, bad = 0; uint32_t best = 0;
    depth++;
    for (int k = 0; k < nc; k++) {
        uint32_t from = k ? cut[k - 1] + 1 : start, len = cut[k] - from;
        while (len && isspace((unsigned char)l->p[from])) from++, len--;
        char comb = 0; if (rel && len && (l->p[from] == '>' || l->p[from] == '+' || l->p[from] == '~')) { comb = l->p[from]; from++; len--; }
        char *buf = malloc((size_t)len + 2); if (!buf) { bad = 1; break; }
        memcpy(buf, l->p + from, len); buf[len] = '{'; buf[len + 1] = 0;
        lex sl = { buf, len + 1, 0, l->vw, l->vh, s };
        vec comps, attrs; vec_init(&comps, MEM_STYLE); vec_init(&attrs, MEM_STYLE); int pe, term; uint32_t spec = 0;
        int ok = len && parse_selector(s, &sl, &comps, &attrs, &pe, &spec, &term) && pe == PE_NONE && sl.i >= len;
        if (ok) {
            uint32_t base = s->comps.len;
            if (rel) { scomp sc; memset(&sc, 0, sizeof sc); spseudo p; memset(&p, 0, sizeof p); p.kind = SP_SCOPE; scomp *q = vec_push(&s->comps, sizeof(scomp)); if (q) { *q = sc; q->ps = s->pseudos.len; spseudo *pp = vec_push(&s->pseudos, sizeof(spseudo)); if (pp) { *pp = p; q->nps = 1; } } }
            for (uint32_t c = 0; c < comps.len; c++) {
                scomp *src = vec_at(&comps, sizeof(scomp), c), *q = vec_push(&s->comps, sizeof(scomp)); if (!q) break; *q = *src;
                if (q->nattr) { uint32_t nb = s->attrs.len; for (uint32_t z = 0; z < q->nattr; z++) { sattr *sa = vec_push(&s->attrs, sizeof(sattr)); if (sa) *sa = *(sattr *)vec_at(&attrs, sizeof(sattr), src->attr + z); } q->attr = nb; }
                if (rel && !c) q->comb = comb ? (uint8_t)comb : ' ';
            }
            uint32_t n = s->comps.len - base; memset(&rules[got], 0, sizeof rules[got]); rules[got].sel = base; rules[got].ncomp = (uint8_t)(n > 255 ? 255 : n); got++;
            if (spec > best) best = spec;
        } else bad = 1;
        vec_free(&comps, sizeof(scomp)); vec_free(&attrs, sizeof(sattr)); free(buf);
    }
    depth--;
    if (!got || (bad && !forgiving)) return 0;
    *first_out = (int)s->subs.len; *n_out = got; *spec_out = best;
    for (int k = 0; k < got; k++) { crule *r = vec_push(&s->subs, sizeof(crule)); if (r) *r = rules[k]; else *n_out = k; }
    return 1;
}
static int more_pseudo(const char *nm, spseudo *p, int *never_pe) {
    static const struct { const char *n; uint8_t kind; } t[] = {
        { "focus-within", SP_FOCUS_WITHIN }, { "valid", SP_VALID }, { "invalid", SP_INVALID }, { "in-range", SP_INRANGE }, { "out-of-range", SP_OUTRANGE }, { "placeholder-shown", SP_PLACEHOLDER_SHOWN }, { "required", SP_REQUIRED }, { "optional", SP_OPTIONAL }, { "read-only", SP_READONLY }, { "read-write", SP_READWRITE },
        { "defined", SP_DEFINED }, { "popover-open", SP_POPOVER }, { "open", SP_OPEN }, { "any-link", SP_ANYLINK }, { "-webkit-any-link", SP_ANYLINK }, { "heading", SP_HEADING } };
    static const char *const never[] = { "fullscreen", "modal", "autofill", "-webkit-autofill", "user-valid", "user-invalid", "indeterminate", "default", "playing", "paused", "picture-in-picture", "-moz-focusring", "host" };
    static const char *const pe[] = { "selection", "placeholder", "marker", "backdrop", "file-selector-button", "-webkit-input-placeholder", "-moz-placeholder", "-webkit-scrollbar", "-webkit-scrollbar-thumb", "-webkit-scrollbar-track", "-webkit-search-decoration", "-webkit-search-cancel-button", "-webkit-inner-spin-button", "-webkit-outer-spin-button", "-webkit-details-marker", "-moz-focus-inner", "details-content", "view-transition" };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcasecmp(nm, t[i].n)) { p->kind = t[i].kind; if (p->kind == SP_HEADING) p->a = 0x7e; return 1; }
    for (size_t i = 0; i < sizeof never / sizeof *never; i++) if (!strcasecmp(nm, never[i])) { p->kind = SP_NEVER; return 1; }
    for (size_t i = 0; i < sizeof pe / sizeof *pe; i++) if (!strcasecmp(nm, pe[i])) { p->kind = SP_NEVER; if (never_pe) *never_pe = 1; return 1; }
    return 0;
}
static int parse_selector(cs_set *s, lex *l, vec *comps_out, vec *attrs_out, int *pseudo_elem, uint32_t *spec, int *terminator) {
    int valid = 1; int have_comp = 0; scomp cur; memset(&cur, 0, sizeof cur); uint32_t a = 0, b = 0, c = 0; int pending_comb = 0; int saw_ws = 0; int started = 0;
    *pseudo_elem = PE_NONE; uint32_t na0 = attrs_out->len;
    vec cls; vec_init(&cls, MEM_STYLE); (void)cls;
    int ncls_local = 0;
    char clsbuf[512]; size_t clsl = 0;
    tok t; int expect_simple = 1;
    for (;;) {
        uint32_t save = l->i; if (!next_tok(l, &t)) { *terminator = T_EOF; break; }
        if (t.type == T_COMMA || t.type == T_LBRACE) { *terminator = t.type; break; }
        if (t.type == T_WS) { saw_ws = 1; continue; }
        int is_comb = (t.type == T_DELIM && (t.delim == '>' || t.delim == '+' || t.delim == '~'));
        if (is_comb || (saw_ws && have_comp && !is_comb && started && 0)) {}
        if (is_comb) {
            if (!have_comp) { valid = 0; continue; }
            { cur.ncls = (uint32_t)ncls_local; cur.cls = ncls_local ? cs_extra_add(s, clsbuf, (uint32_t)clsl) : 0; scomp *p = vec_push(comps_out, sizeof(scomp)); if (p) *p = cur; }
            memset(&cur, 0, sizeof cur); ncls_local = 0; clsl = 0; have_comp = 0; pending_comb = t.delim; saw_ws = 0; cur.comb = (uint8_t)pending_comb; started = 1; expect_simple = 1; continue;
        }
        if (saw_ws && have_comp) {
            scomp *p; cur.ncls = (uint32_t)ncls_local; cur.cls = ncls_local ? cs_extra_add(s, clsbuf, (uint32_t)clsl) : 0;
            p = vec_push(comps_out, sizeof(scomp)); if (p) *p = cur;
            memset(&cur, 0, sizeof cur); ncls_local = 0; clsl = 0; have_comp = 0; cur.comb = ' '; started = 1; expect_simple = 1;
        }
        saw_ws = 0;
        if (*pseudo_elem != PE_NONE) { valid = 0; }
        switch (t.type) {
        case T_IDENT: if (!expect_simple || cur.tag) { valid = 0; break; } cur.tag = extra_str(s, l, &t, 0); have_comp = 1; c++; break;
        case T_DELIM:
            if (t.delim == '*') { if (!expect_simple) { valid = 0; break; } have_comp = 1; cur.tag = 0; break; }
            if (t.delim == '.') { tok n; if (!next_tok(l, &n) || n.type != T_IDENT) { valid = 0; break; } char nm[128]; uint32_t k = tok_str(l, &n, nm, sizeof nm, 0);
                if (clsl + k + 2 < sizeof clsbuf) { memcpy(clsbuf + clsl, nm, k); clsl += k; clsbuf[clsl++] = 0; ncls_local++; } have_comp = 1; b++; break; }
            if (t.delim == '|') { valid = 0; break; }
            valid = 0; break;
        case T_HASH: if (cur.id) { valid = 0; break; } cur.id = extra_str(s, l, &t, 0); have_comp = 1; a++; break;
        case T_LBRACK: {
            tok n; do { next_tok(l, &n); } while (n.type == T_WS);
            if (n.type != T_IDENT) { valid = 0; while (n.type != T_RBRACK && n.type != T_EOF) next_tok(l, &n); break; }
            sattr at; memset(&at, 0, sizeof at); at.name = extra_str(s, l, &n, 0);
            do { next_tok(l, &n); } while (n.type == T_WS);
            if (n.type == T_RBRACK) { at.op = 0; }
            else if ((n.type == T_DELIM && (n.delim == '=' || n.delim == '^' || n.delim == '$' || n.delim == '*')) || n.type == T_INCL || n.type == T_DASH) {
                at.op = n.type == T_INCL ? 2 : n.type == T_DASH ? 3 : 1;
                if (n.type == T_DELIM && n.delim != '=') { at.op = n.delim == '^' ? 4 : n.delim == '$' ? 5 : 6; next_tok(l, &n); if (n.type != T_DELIM || n.delim != '=') valid = 0; }
                do { next_tok(l, &n); } while (n.type == T_WS);
                if (n.type == T_IDENT || n.type == T_STR) at.val = extra_str(s, l, &n, n.type == T_STR); else { valid = 0; }
                if (n.type == T_NUM || n.type == T_DIM) valid = 0;
                do { next_tok(l, &n); } while (n.type == T_WS);
                { char fl[8]; if (n.type == T_IDENT && (tok_str(l, &n, fl, sizeof fl, 0), fl[0] && !fl[1] && strchr("isIS", fl[0]))) { at.flag = (fl[0] == 'i' || fl[0] == 'I') ? 1 : 2; do { next_tok(l, &n); } while (n.type == T_WS); } }
                if (n.type != T_RBRACK) { valid = 0; while (n.type != T_RBRACK && n.type != T_EOF) next_tok(l, &n); }
            } else { valid = 0; while (n.type != T_RBRACK && n.type != T_EOF) next_tok(l, &n); }
            if (valid) { if (!cur.nattr) cur.attr = attrs_out->len; sattr *p = vec_push(attrs_out, sizeof(sattr)); if (p) { *p = at; cur.nattr++; } }
            have_comp = 1; b++; break; }
        case T_COLON: {
            tok n; int dbl = 0; if (!next_tok(l, &n)) { valid = 0; break; }
            if (n.type == T_COLON) { dbl = 1; if (!next_tok(l, &n)) { valid = 0; break; } }
            char nm[64];
            if (n.type == T_IDENT && !dbl && (tok_str(l, &n, nm, sizeof nm, 0), !strcasecmp(nm, "host"))) { spseudo p; memset(&p, 0, sizeof p); p.kind = SP_HOST; if (!add_cond(s, &cur, p)) valid = 0; b++; }
            else if (n.type == T_FUNC && (tok_str(l, &n, nm, sizeof nm, 0), (!dbl && !strcasecmp(nm, "host")) || (dbl && !strcasecmp(nm, "slotted")))) {
                spseudo p; memset(&p, 0, sizeof p); p.kind = dbl ? SP_SLOTTED : SP_HOST; int first = 0, cnt = 0; uint32_t sp = 0;
                if (!parse_sel_args(s, l, 0, 0, &first, &cnt, &sp)) valid = 0; else { p.a = first; p.b = cnt; a += sp >> 16; b += (sp >> 8) & 255; c += sp & 255; if (dbl) c++; else b++; if (!add_cond(s, &cur, p)) valid = 0; }
            }
            else if (n.type == T_IDENT) { tok_str(l, &n, nm, sizeof nm, 0);
                if (!strcasecmp(nm, "first-child") && !dbl) { cur.pseudo_cls |= PC_FIRST_CHILD; b++; }
                else if (!strcasecmp(nm, "link") && !dbl) { cur.pseudo_cls |= PC_LINK; b++; }
                else if (!strcasecmp(nm, "visited") && !dbl) { cur.pseudo_cls |= PC_VISITED; b++; }
                else if (!strcasecmp(nm, "hover") && !dbl) { cur.pseudo_cls |= PC_HOVER; b++; }
                else if (!strcasecmp(nm, "active") && !dbl) { cur.pseudo_cls |= PC_ACTIVE; b++; }
                else if (!strcasecmp(nm, "focus") && !dbl) { cur.pseudo_cls |= PC_FOCUS; b++; }
                else if (!strcasecmp(nm, "before")) { *pseudo_elem = PE_BEFORE; c++; }
                else if (!strcasecmp(nm, "after")) { *pseudo_elem = PE_AFTER; c++; }
                else if (!strcasecmp(nm, "first-line")) { s->has_first_pe = 1; *pseudo_elem = PE_FIRST_LINE; c++; }
                else if (!strcasecmp(nm, "first-letter")) { s->has_first_pe = 1; *pseudo_elem = PE_FIRST_LETTER; c++; }
                else if (!strcasecmp(nm, "focus-visible") && !dbl) { cur.pseudo_cls |= PC_FOCUS; b++; }
                else { spseudo p; memset(&p, 0, sizeof p); int pe = 0; if ((!dbl && simple_pseudo(nm, &p)) || more_pseudo(nm, &p, &pe)) { if (!add_cond(s, &cur, p)) valid = 0; if (pe) c++; else b++; } else valid = 0; }
            } else if (n.type == T_FUNC && !dbl) {
                tok_str(l, &n, nm, sizeof nm, 0);
                if (!strcasecmp(nm, "not") || !strcasecmp(nm, "is") || !strcasecmp(nm, "where") || !strcasecmp(nm, "has") || !strcasecmp(nm, "-webkit-any") || !strcasecmp(nm, "-moz-any")) {
                    int isnot = !strcasecmp(nm, "not"), ishas = !strcasecmp(nm, "has"), where = !strcasecmp(nm, "where");
                    int first = 0, cnt = 0; uint32_t sp = 0;
                    if (!parse_sel_args(s, l, ishas, !isnot && !ishas, &first, &cnt, &sp)) { valid = 0; have_comp = 1; break; }
                    spseudo p; memset(&p, 0, sizeof p); p.kind = ishas ? SP_HAS : SP_IS; p.neg = (uint8_t)isnot; p.a = first; p.b = cnt;
                    if (!where) { a += sp >> 16; b += (sp >> 8) & 255; c += sp & 255; }
                    if (!add_cond(s, &cur, p)) valid = 0;
                    have_comp = 1; break; }
                if (!strcasecmp(nm, "heading")) {
                    spseudo p; memset(&p, 0, sizeof p); p.kind = SP_HEADING;
                    uint32_t from = l->i; while (l->i < l->n && l->p[l->i] != ')' && l->p[l->i] != '{') l->i++;
                    char arg[96]; uint32_t an = l->i - from; if (an >= sizeof arg || l->i >= l->n || l->p[l->i] != ')') { valid = 0; have_comp = 1; break; }
                    memcpy(arg, l->p + from, an); arg[an] = 0; l->i++;
                    int ok = 1; char *it = arg;
                    while (ok && it) {
                        char *comma = strchr(it, ','); if (comma) *comma = 0;
                        int32_t ea = 0, eb = 0; if (!parse_nth(it, &ea, &eb)) { ok = 0; break; }
                        it = comma ? comma + 1 : 0;
                        for (int lv = 1; lv <= 6; lv++) { int hit = 0; if (!ea) hit = lv == eb; else { int32_t k = lv - eb; hit = k % ea == 0 && k / ea >= 0; } if (hit) p.a |= 1 << lv; }
                    }
                    if (!ok || !add_cond(s, &cur, p)) valid = 0; b++; have_comp = 1; break; }
                if (!strncasecmp(nm, "nth-", 4)) {
                    spseudo p; memset(&p, 0, sizeof p); p.kind = SP_NTH;
                    if (!strcasecmp(nm, "nth-last-child")) p.flags = 1; else if (!strcasecmp(nm, "nth-of-type")) p.flags = 2; else if (!strcasecmp(nm, "nth-last-of-type")) p.flags = 3; else if (strcasecmp(nm, "nth-child")) p.kind = SP_NEVER;
                    uint32_t from = l->i; while (l->i < l->n && l->p[l->i] != ')' && l->p[l->i] != '{') l->i++;
                    char arg[64]; uint32_t an = l->i - from; if (an >= sizeof arg || l->i >= l->n || l->p[l->i] != ')') { valid = 0; have_comp = 1; break; }
                    memcpy(arg, l->p + from, an); arg[an] = 0; l->i++;
                    if (p.kind != SP_NTH || !parse_nth(arg, &p.a, &p.b) || !add_cond(s, &cur, p)) valid = 0; b++; have_comp = 1; break; }
                tok x; do { next_tok(l, &x); } while (x.type == T_WS);
                if (!strcasecmp(nm, "lang") && x.type == T_IDENT) { cur.pseudo_cls |= PC_LANG; cur.lang = extra_str(s, l, &x, 0); b++; do { next_tok(l, &x); } while (x.type == T_WS); if (x.type != T_RPAREN) valid = 0; }
                else { valid = 0; int d = 1; while (d > 0 && x.type != T_EOF) { if (x.type == T_FUNC || x.type == T_LPAREN) d++; if (x.type == T_RPAREN) d--; if (d > 0) next_tok(l, &x); } }
            } else valid = 0;
            have_comp = 1; break; }
        default: valid = 0; break;
        }
        expect_simple = 0; (void)save;
    }
    if (!have_comp) valid = 0;
    if (valid) { cur.ncls = (uint32_t)ncls_local; cur.cls = ncls_local ? cs_extra_add(s, clsbuf, (uint32_t)clsl) : 0; scomp *p = vec_push(comps_out, sizeof(scomp)); if (p) *p = cur; }
    *spec = (a << 16) | (b << 8) | c; if (a > 255) *spec = 0xff0000 | (b << 8) | c;
    (void)na0; (void)started; (void)ncls_local;
    return valid;
}
static void skip_block(lex *l) {
    int d = 1; tok t;
    while (d > 0 && next_tok(l, &t)) { if (t.type == T_LBRACE) d++; else if (t.type == T_RBRACE) d--; }
}
static uint32_t parse_media(lex *l, int *has_block, uint32_t *consumed_until) {
    uint32_t from = l->i, to = l->i; tok t; *has_block = 0;
    for (;;) {
        uint32_t save = l->i;
        if (!next_tok(l, &t)) { to = l->i; break; }
        if (t.type == T_LBRACE) { *has_block = 1; to = save; break; }
        if (t.type == T_SEMI) { to = save; break; }
        to = l->i;
    }
    *consumed_until = l->i;
    char q[512]; size_t n = to > from ? to - from : 0; if (n >= sizeof q) return 0;
    for (size_t k = 0; k < n; k++) { char c = l->p[from + k]; q[k] = c == '\n' || c == '\r' || c == '\t' || c == '\f' ? ' ' : c; } q[n] = 0;
    uint32_t mask = cs_media_matches(q, l->vw > 0 ? l->vw : 800, l->vh > 0 ? l->vh : 600) ? MEDIA_SCREEN : 0;
    if (!n || strspn(q, " ") == n) return MEDIA_SCREEN | MEDIA_PRINT;
    if (strstr(q, "print") && !strstr(q, "not")) mask |= MEDIA_PRINT;
    return mask;
}

static int add_rule(cs_set *s, uint32_t sel_start, uint32_t ncomp, int pseudo, uint32_t spec, int origin, uint32_t decl_start, uint32_t ndecl, uint32_t media) {
    crule *r = vec_push(&s->rules, sizeof(crule)); if (!r) return 0;
    r->sel = sel_start; r->ncomp = (uint8_t)(ncomp > 255 ? 255 : ncomp); r->decl = decl_start; r->ndecl = ndecl; r->order = s->order++; r->spec = spec;
    r->origin = (uint8_t)origin; r->layer = s->cur_layer; r->scope = s->cur_scope; r->hostkind = 0;
    for (uint32_t c = 0; c < r->ncomp; c++) { const scomp *q = vec_at(&s->comps, sizeof(scomp), sel_start + c);
        for (uint32_t i = 0; i < q->nps; i++) { const spseudo *ps = vec_at(&s->pseudos, sizeof(spseudo), q->ps + i); if (ps->kind == SP_SLOTTED) r->hostkind = 2; else if (ps->kind == SP_HOST && c + 1 == r->ncomp) r->hostkind = 1; } } r->pseudo = (uint8_t)pseudo; r->media_ok = (uint8_t)(media & MEDIA_SCREEN ? 1 : 0);
    return 1;
}

static uint8_t layer_id(cs_set *s, const char *name) {
    if (name) for (uint32_t i = 0; i < s->layers.len; i++) { uint32_t off = *(uint32_t *)vec_at(&s->layers, 4, i); if (off && !strcmp(cs_extra(s, off), name)) return (uint8_t)(i + 1); }
    if (s->layers.len >= 254) return 254;
    uint32_t off = name ? cs_extra_add(s, name, (uint32_t)strlen(name)) : 0; uint32_t *p = vec_push(&s->layers, 4); if (p) *p = off;
    return (uint8_t)s->layers.len;
}
static int supports_cond(cs_set *s, const char *q, int depth) {
    if (depth > 8) return 0;
    int result = -1, op = 0, neg = 0;
    while (*q) {
        while (*q == ' ') q++; if (!*q) break;
        if (!strncasecmp(q, "not", 3) && (q[3] == ' ' || q[3] == '(')) { neg = 1; q += 3; continue; }
        if (!strncasecmp(q, "and", 3) && (q[3] == ' ' || q[3] == '(')) { op = 1; q += 3; continue; }
        if (!strncasecmp(q, "or", 2) && (q[2] == ' ' || q[2] == '(')) { op = 2; q += 2; continue; }
        const char *fn = q; while (*q && *q != '(' && *q != ' ') q++; size_t fl = (size_t)(q - fn);
        if (*q != '(') return 0;
        const char *open = ++q; int d = 0; while (*q && !(*q == ')' && !d)) { if (*q == '(') d++; else if (*q == ')') d--; q++; }
        if (!*q) return 0;
        size_t n = (size_t)(q - open); q++; char in[512]; if (n >= sizeof in - 4) return 0; memcpy(in, open, n); in[n] = 0;
        int v = 0; const char *p = in; while (*p == ' ') p++;
        if (fl) {
            if (fl == 8 && !strncasecmp(fn, "selector", 8)) { in[n] = '{'; in[n + 1] = '}'; in[n + 2] = 0; cs_set t; cs_init(&t); cs_parse(&t, in, (uint32_t)n + 2, ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0); v = t.rules.len > 0; cs_free(&t); }
        } else if (*p == '(' || !strncasecmp(p, "not ", 4) || !strncasecmp(p, "not(", 4)) v = supports_cond(s, p, depth + 1);
        else if (p[0] == '-' && p[1] == '-') v = strchr(p, ':') != 0;
        else if (strchr(p, ':')) { cs_set t; cs_init(&t); vec dv; vec_init(&dv, MEM_STYLE); cs_parse_declarations(&t, p, (uint32_t)strlen(p), &dv); v = dv.len > 0; vec_free(&dv, sizeof(cdecl_t)); cs_free(&t); }
        if (neg) v = !v; neg = 0;
        result = result < 0 ? v : op == 2 ? result || v : result && v;
    }
    return result > 0;
}
static int container_matches(const char *q, int vw, int vh) {
    if (strstr(q, "style(") || strstr(q, "scroll-state(")) return 0;
    const char *p = q; if (*p != '(' && strncasecmp(p, "not", 3)) { while (*p && *p != ' ' && *p != '(') p++; while (*p == ' ') p++; }
    char b[1024]; size_t n = 0;
    while (*p && n + 8 < sizeof b) { if (!strncasecmp(p, "inline-size", 11)) { memcpy(b + n, "width", 5); n += 5; p += 11; } else if (!strncasecmp(p, "block-size", 10)) { memcpy(b + n, "height", 6); n += 6; p += 10; } else b[n++] = *p++; }
    b[n] = 0; return n && cs_media_matches(b, vw, vh);
}

static void face_value(const lex *l, uint32_t from, uint32_t to, char *out, size_t cap) {
    while (from < to && isspace((unsigned char)l->p[from])) from++;
    while (to > from && isspace((unsigned char)l->p[to - 1])) to--;
    if (to - from >= 2 && (l->p[from] == '"' || l->p[from] == '\'') && l->p[to - 1] == l->p[from]) { from++; to--; }
    size_t n = to - from; if (n >= cap) n = 0;
    memcpy(out, l->p + from, n); out[n] = 0;
}
static int face_source(const char *s, size_t n, size_t *at, size_t *len) {
    for (size_t i = 0; i + 4 < n; i++) {
        if (strncasecmp(s + i, "url(", 4)) continue;
        size_t a = i + 4; while (a < n && isspace((unsigned char)s[a])) a++;
        char q = a < n && (s[a] == '"' || s[a] == '\'') ? s[a++] : 0;
        size_t b = a; while (b < n && (q ? s[b] != q : s[b] != ')')) b++;
        size_t e = b; while (e < n && s[e] != ',') e++;
        int ok = b > a + 5 && !strncasecmp(s + a, "data:", 5);
        for (size_t k = a; k + 4 <= b && !ok; k++) ok = !strncasecmp(s + k, ".ttf", 4) || !strncasecmp(s + k, ".otf", 4);
        for (size_t k = b; k + 8 <= e && !ok; k++) ok = !strncasecmp(s + k, "truetype", 8) || !strncasecmp(s + k, "opentype", 8);
        if (ok) { *at = a; *len = b - a; return 1; }
        i = e;
    }
    return 0;
}
static void parse_font_face(cs_set *s, lex *l) {
    tok t; do { if (!next_tok(l, &t)) return; } while (t.type == T_WS);
    if (t.type != T_LBRACE) return;
    uint32_t from = l->i; skip_block(l);
    uint32_t end = l->i > from ? l->i - 1 : from;
    char family[48] = "", weight[16] = ""; const char *src = 0; size_t srclen = 0;
    for (uint32_t i = from; i < end;) {
        while (i < end && (isspace((unsigned char)l->p[i]) || l->p[i] == ';')) i++;
        uint32_t name = i; while (i < end && l->p[i] != ':' && l->p[i] != ';') i++;
        uint32_t nend = i; if (i >= end || l->p[i] != ':') continue;
        uint32_t val = ++i; char q = 0; int depth = 0;
        for (; i < end; i++) { char c = l->p[i]; if (q) { if (c == q) q = 0; } else if (c == '"' || c == '\'') q = c; else if (c == '(') depth++; else if (c == ')') depth--; else if (c == ';' && depth <= 0) break; }
        while (nend > name && isspace((unsigned char)l->p[nend - 1])) nend--;
        size_t nl = nend - name;
        if (nl == 11 && !strncasecmp(l->p + name, "font-family", 11)) face_value(l, val, i, family, sizeof family);
        else if (nl == 11 && !strncasecmp(l->p + name, "font-weight", 11)) face_value(l, val, i, weight, sizeof weight);
        else if (nl == 3 && !strncasecmp(l->p + name, "src", 3)) { size_t a, n; if (face_source(l->p + val, i - val, &a, &n)) { src = l->p + val + a; srclen = n; } }
    }
    int id = src ? font_web_family(family) : 0;
    if (!id || !srclen || srclen > 65535 || s->nfaces >= 24) return;
    cs_face *f = realloc(s->faces, (size_t)(s->nfaces + 1) * sizeof *f); if (!f) return; s->faces = f;
    int w = !strcasecmp(weight, "bold") ? 700 : atoi(weight);
    f[s->nfaces].family = (uint8_t)id; f[s->nfaces].weight = (uint16_t)(w > 0 && w <= 1000 ? w : 400);
    f[s->nfaces].url = malloc(srclen + 1); if (f[s->nfaces].url) { memcpy(f[s->nfaces].url, src, srclen); f[s->nfaces].url[srclen] = 0; s->nfaces++; }
}
static void parse_keyframes(cs_set *s, lex *l) {
    tok t; char name[64] = ""; uint32_t len = 0;
    for (;;) { if (!next_tok(l, &t)) return; if (t.type == T_LBRACE) break; if (t.type == T_SEMI) return; if (t.type == T_IDENT || t.type == T_STR) len = tok_str(l, &t, name, sizeof name, t.type == T_STR); }
    uint32_t first = s->decls.len, count = 0;
    for (;;) {
        int last = 0;
        for (;;) {
            if (!next_tok(l, &t)) return; if (t.type == T_LBRACE || t.type == T_RBRACE) break;
            if (t.type == T_IDENT) { char w[8]; tok_str(l, &t, w, sizeof w, 0); if (!strcasecmp(w, "to")) last = 1; }
            else if (t.type == T_PCT && t.num == 100) last = 1;
        }
        if (t.type == T_RBRACE) break;
        vec dv; vec_init(&dv, MEM_STYLE); parse_block(s, l, &dv, 1);
        if (last) for (uint32_t k = 0; k < dv.len; k++) { const cdecl_t *src = vec_at(&dv, sizeof(cdecl_t), k); if (src->prop >= P__LONGHANDS) continue; cdecl_t *d = vec_push(&s->decls, sizeof(cdecl_t)); if (d) { *d = *src; d->important = 0; count++; } }
        vec_free(&dv, sizeof(cdecl_t));
    }
    if (!len) return;
    uint32_t *f = vec_push(&s->frames, 12); if (!f) return;
    f[0] = cs_extra_add(s, name, len); f[1] = first; f[2] = count;
}
static int parse_rules(cs_set *s, lex *l, int origin, uint32_t media_mask, cs_import_fn import, void *ctx, int depth, int in_media) {
    int seen_rule = 0, at_start = 1;
    for (;;) {
        tok t;
        do { if (!next_tok(l, &t)) return 1; } while (t.type == T_WS || t.type == T_CDO || t.type == T_CDC);
        if (in_media && t.type == T_RBRACE) return 1;
        if (t.type == T_ATKW) {
            char nm[32]; tok_str(l, &t, nm, sizeof nm, 0);
            if (!strcasecmp(nm, "charset") && at_start) { tok x; do { next_tok(l, &x); } while (x.type != T_SEMI && x.type != T_EOF); at_start = 0; continue; }
            at_start = 0;
            if (!strcasecmp(nm, "import")) {
                tok x; do { next_tok(l, &x); } while (x.type == T_WS);
                char url[1024] = ""; int ok = 0;
                if (x.type == T_STR || x.type == T_URI) { tok_str(l, &x, url, sizeof url, x.type == T_STR); ok = 1; }
                else if (x.type == T_FUNC) { tok y; do { next_tok(l, &y); } while (y.type == T_WS); if (y.type == T_STR) { tok_str(l, &y, url, sizeof url, 1); ok = 1; } while (y.type != T_RPAREN && y.type != T_SEMI && y.type != T_EOF) next_tok(l, &y); }
                int hb; uint32_t cu; uint32_t m = parse_media(l, &hb, &cu);
                if (hb) { skip_block(l); ok = 0; }
                if (ok && (m & media_mask) && !seen_rule && import && depth < 8) import(ctx, url, m & media_mask);
                continue;
            }
            if (!strcasecmp(nm, "media")) {
                int hb; uint32_t cu; uint32_t m = parse_media(l, &hb, &cu);
                if (!hb) continue;
                if (m & media_mask) parse_rules(s, l, origin, m & media_mask, import, ctx, depth, 1); else skip_block(l);
                seen_rule = 1; continue;
            }
            if (!strcasecmp(nm, "supports") || !strcasecmp(nm, "layer") || !strcasecmp(nm, "container")) {
                uint32_t from = l->i, to = l->i; tok x; int hb = 0, depth_p = 0;
                for (;;) { uint32_t save = l->i; if (!next_tok(l, &x)) { to = l->i; break; } if (x.type == T_FUNC || x.type == T_LPAREN) depth_p++; else if (x.type == T_RPAREN) depth_p--;
                    if (x.type == T_LBRACE) { hb = 1; to = save; break; } if (x.type == T_SEMI && depth_p <= 0) { to = save; break; } }
                char q[1024]; size_t qn = to - from; if (qn >= sizeof q) qn = 0; memcpy(q, l->p + from, qn); q[qn] = 0;
                for (size_t k = 0; k < qn; k++) if (q[k] == '\n' || q[k] == '\t' || q[k] == '\r') q[k] = ' ';
                char *qs = q; while (*qs == ' ') qs++; { size_t z = strlen(qs); while (z && qs[z - 1] == ' ') qs[--z] = 0; }
                if (!strcasecmp(nm, "layer")) {
                    if (!hb) { for (char *p = strtok(qs, ", "); p; p = strtok(0, ", ")) layer_id(s, p); continue; }
                    uint8_t outer = s->cur_layer; s->cur_layer = layer_id(s, *qs ? qs : 0);
                    parse_rules(s, l, origin, media_mask, import, ctx, depth, 1); s->cur_layer = outer;
                } else if (hb) {
                    int yes = !strcasecmp(nm, "supports") ? supports_cond(s, qs, 0) : container_matches(qs, l->vw > 0 ? l->vw : 800, l->vh > 0 ? l->vh : 600);
                    if (yes) parse_rules(s, l, origin, media_mask, import, ctx, depth, 1); else skip_block(l);
                }
                seen_rule = 1; continue;
            }
            if (!strcasecmp(nm, "font-face")) { parse_font_face(s, l); seen_rule = 1; continue; }
            if (!strcasecmp(nm, "keyframes") || !strcasecmp(nm, "-webkit-keyframes")) { parse_keyframes(s, l); seen_rule = 1; continue; }
            { tok x; int d = 0; while (next_tok(l, &x)) { if (x.type == T_SEMI && d == 0) break; if (x.type == T_LBRACE) { skip_block(l); break; } (void)d; } }
            continue;
        }
        at_start = 0;
        l->i = t.type == T_HASH ? t.s - 1 : t.s;
        vec comps_tmp; vec_init(&comps_tmp, MEM_STYLE); vec attrs_tmp; vec_init(&attrs_tmp, MEM_STYLE);
        typedef struct { uint32_t cstart, cend, astart, aend; int pe; uint32_t spec; int valid; } selinfo;
        vec selv; vec_init(&selv, MEM_STYLE); int group_valid = 1; int term = T_EOF;
        for (;;) {
            uint32_t cs0 = comps_tmp.len, as0 = attrs_tmp.len; int pe; uint32_t spec = 0; int tm = 0;
            int v = parse_selector(s, l, &comps_tmp, &attrs_tmp, &pe, &spec, &tm);
            { selinfo *si = vec_push(&selv, sizeof(selinfo)); if (si) { si->cstart = cs0; si->cend = comps_tmp.len; si->astart = as0; si->aend = attrs_tmp.len; si->pe = pe; si->spec = spec; si->valid = v; } }
            if (!v) group_valid = 0;
            if (tm == T_COMMA) continue;
            term = tm; break;
        }
        if (term == T_EOF) { vec_free(&comps_tmp, sizeof(scomp)); vec_free(&attrs_tmp, sizeof(sattr)); vec_free(&selv, sizeof(selinfo)); return 1; }
        uint32_t dstart = s->decls.len; vec dv; vec_init(&dv, MEM_STYLE);
        parse_block(s, l, &dv, 1);
        if (group_valid) {
            for (uint32_t k = 0; k < dv.len; k++) { cdecl_t *d = vec_push(&s->decls, sizeof(cdecl_t)); if (d) *d = ((cdecl_t *)dv.data)[k]; }
            for (uint32_t k = 0; k < selv.len; k++) {
                selinfo *sel = (selinfo *)selv.data + k;
                uint32_t cbase = s->comps.len, nc = sel->cend - sel->cstart;
                for (uint32_t q = 0; q < nc; q++) {
                    scomp *src = (scomp *)vec_at(&comps_tmp, sizeof(scomp), sel->cstart + q), *d = vec_push(&s->comps, sizeof(scomp)); if (!d) break; *d = *src;
                    if (d->nattr) { uint32_t nb = s->attrs.len; for (uint32_t z = 0; z < d->nattr; z++) { sattr *sa = vec_push(&s->attrs, sizeof(sattr)); if (sa) *sa = *(sattr *)vec_at(&attrs_tmp, sizeof(sattr), src->attr + z); } d->attr = nb; }
                }
                if (nc && !add_rule(s, cbase, nc, sel->pe, sel->spec, origin, dstart, dv.len, media_mask)) { vec_free(&dv, sizeof(cdecl_t)); return 0; }
            }
        }
        seen_rule = 1;
        vec_free(&dv, sizeof(cdecl_t)); vec_free(&comps_tmp, sizeof(scomp)); vec_free(&attrs_tmp, sizeof(sattr)); vec_free(&selv, sizeof(selinfo));
    }
}

int cs_parse(cs_set *s, const char *src, uint32_t len, int origin, uint32_t media_mask, cs_import_fn import, void *ctx, int depth) {
    char *z = 0; size_t fl = 0;
    if (cs_has_nesting(src, len)) { z = cs_flatten_nesting(src, len, &fl); if (z) { src = z; len = (uint32_t)fl; } }
    if (!z) { z = malloc((size_t)len + 1); if (!z) return 0; memcpy(z, src, len); z[len] = 0; }
    lex l = { z, len, 0, s->vw, s->vh, s };
    if (len >= 3 && (unsigned char)z[0] == 0xef && (unsigned char)z[1] == 0xbb && (unsigned char)z[2] == 0xbf) l.i = 3;
    int ok = parse_rules(s, &l, origin, media_mask ? media_mask : MEDIA_SCREEN, import, ctx, depth, 0);
    free(z); return ok;
}
