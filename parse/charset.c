#include "charset.h"
#include "encoding.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include "charset_tables.inc"
#include "charset_cjk.inc"
#include "charset_names.inc"

static void norm(const char *in, char *out, size_t cap) {
    size_t k = 0; while (*in && isspace((unsigned char)*in)) in++;
    for (; *in && k + 1 < cap; in++) { if (isspace((unsigned char)*in) || *in == ';' || *in == '"' || *in == '\'') break; out[k++] = (char)tolower((unsigned char)*in); }
    out[k] = 0;
}
enum { MB_NONE, MB_SJIS, MB_EUCJP, MB_GBK, MB_BIG5, MB_EUCKR, MB_JIS };
static int mb_label(const char *l) {
    static const struct { const char *n; int k; } m[] = {
        { "shift_jis", MB_SJIS }, { "shift-jis", MB_SJIS }, { "sjis", MB_SJIS }, { "x-sjis", MB_SJIS }, { "windows-31j", MB_SJIS }, { "cp932", MB_SJIS }, { "ms_kanji", MB_SJIS }, { "ms932", MB_SJIS },
        { "euc-jp", MB_EUCJP }, { "x-euc-jp", MB_EUCJP }, { "iso-2022-jp", MB_JIS },
        { "gbk", MB_GBK }, { "gb2312", MB_GBK }, { "gb_2312-80", MB_GBK }, { "x-gbk", MB_GBK }, { "chinese", MB_GBK }, { "cp936", MB_GBK }, { "gb18030", MB_GBK },
        { "big5", MB_BIG5 }, { "big5-hkscs", MB_BIG5 }, { "cn-big5", MB_BIG5 }, { "x-x-big5", MB_BIG5 }, { "cp950", MB_BIG5 },
        { "euc-kr", MB_EUCKR }, { "ks_c_5601-1987", MB_EUCKR }, { "ks_c_5601", MB_EUCKR }, { "windows-949", MB_EUCKR }, { "korean", MB_EUCKR }, { "cp949", MB_EUCKR } };
    char n[48]; norm(l, n, sizeof n); for (size_t i = 0; i < sizeof m / sizeof *m; i++) if (!strcmp(n, m[i].n)) return m[i].k; return MB_NONE;
}
static const uint16_t *table_for(const char *label) {
    char n[48]; norm(label, n, sizeof n);
    for (size_t i = 0; i < sizeof cs_labels / sizeof *cs_labels; i++) if (!strcmp(n, cs_labels[i].label)) return cs_labels[i].tab;
    return 0;
}
static int is_utf8_label(const char *l) { char n[48]; norm(l, n, sizeof n); return !strcmp(n, "utf-8") || !strcmp(n, "utf8") || !strcmp(n, "unicode-1-1-utf-8"); }
static int is_utf16_label(const char *l, int *be) { char n[48]; norm(l, n, sizeof n); if (!strcmp(n, "utf-16") || !strcmp(n, "utf-16le") || !strcmp(n, "ucs-2")) { *be = 0; return 1; } if (!strcmp(n, "utf-16be")) { *be = 1; return 1; } return 0; }
int charset_known(const char *label) { int be; return label && (is_utf8_label(label) || is_utf16_label(label, &be) || table_for(label) || mb_label(label)); }

static int put_cp(strbuf *o, uint32_t cp) {
    char t[4]; int k;
    if (cp < 0x80) { t[0] = (char)cp; k = 1; } else if (cp < 0x800) { t[0] = (char)(0xc0 | cp >> 6); t[1] = (char)(0x80 | (cp & 63)); k = 2; }
    else { t[0] = (char)(0xe0 | cp >> 12); t[1] = (char)(0x80 | ((cp >> 6) & 63)); t[2] = (char)(0x80 | (cp & 63)); k = 3; }
    return strbuf_append(o, t, (uint32_t)k);
}
static int decode_sb(const uint8_t *b, uint32_t n, const uint16_t *tab, strbuf *o) {
    uint32_t run = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (b[i] < 0x80) { run++; continue; }
        if (run) { if (!strbuf_append(o, b + i - run, run)) return 0; run = 0; }
        uint16_t c = tab[b[i] - 0x80]; if (!put_cp(o, c)) return 0;
    }
    return run ? strbuf_append(o, b + n - run, run) : 1;
}
static uint16_t dbcs(const uint16_t *t, int lo, int hi, uint8_t a, uint8_t b) { return a >= lo && a <= hi && b >= 0x40 && b <= 0xfe ? t[(a - lo) * 191 + (b - 0x40)] : 0; }
static uint16_t jis0208(int row, int cell) {
    int lead = (row - 1) / 2 + (row <= 62 ? 0x81 : 0xc1), trail = (row & 1) ? cell + (cell <= 63 ? 0x3f : 0x40) : cell + 0x9e;
    return dbcs(cjk_sjis, SJIS_LO, SJIS_HI, (uint8_t)lead, (uint8_t)trail);
}
static int decode_mb(const uint8_t *b, uint32_t n, int kind, strbuf *o) {
    int set = 0;
    for (uint32_t i = 0; i < n;) {
        uint8_t a = b[i], c = i + 1 < n ? b[i + 1] : 0; uint32_t cp = 0; uint32_t len = 1;
        if (kind == MB_JIS) {
            if (a == 0x1b && i + 2 < n) { if (c == '$' && (b[i + 2] == '@' || b[i + 2] == 'B')) set = 1; else if (c == '(' && (b[i + 2] == 'B' || b[i + 2] == 'J')) set = 0; else if (c == '(' && b[i + 2] == 'I') set = 2; else { if (!put_cp(o, 0xfffd)) return 0; i++; continue; } i += 3; continue; }
            if (a == '\n' || a == '\r') set = 0;
            if (set == 1 && a >= 0x21 && a <= 0x7e && c >= 0x21 && c <= 0x7e) { cp = jis0208(a - 0x20, c - 0x20); len = 2; }
            else if (set == 2 && a >= 0x21 && a <= 0x5f) cp = 0xff61u + a - 0x21;
            else cp = a < 0x80 ? a : 0xfffd;
        }
        else if (a < 0x80) cp = a;
        else if (kind == MB_SJIS) { if (a >= 0xa1 && a <= 0xdf) cp = 0xff61u + a - 0xa1; else { cp = dbcs(cjk_sjis, SJIS_LO, SJIS_HI, a, c); len = 2; } }
        else if (kind == MB_EUCJP) { if (a == 0x8e && c >= 0xa1 && c <= 0xdf) { cp = 0xff61u + c - 0xa1; len = 2; } else if (a >= 0xa1 && c >= 0xa1 && a <= 0xfe && c <= 0xfe) { cp = jis0208(a - 0xa0, c - 0xa0); len = 2; } else if (a == 0x8f && i + 2 < n) { cp = 0; len = 3; } }
        else if (kind == MB_GBK) { if (a == 0x80) cp = 0x20ac; else { cp = dbcs(cjk_gbk, GBK_LO, GBK_HI, a, c); len = 2; } }
        else if (kind == MB_BIG5) { cp = dbcs(cjk_big5, BIG5_LO, BIG5_HI, a, c); len = 2; }
        else { cp = dbcs(cjk_euckr, EUCKR_LO, EUCKR_HI, a, c); len = 2; }
        if (!cp && a >= 0x80) { cp = 0xfffd; if (len == 2 && c < 0x80) len = 1; }
        if (!put_cp(o, cp)) return 0; i += len;
    }
    return 1;
}
static int valid_utf8(const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n;) {
        uint8_t c = b[i]; int l = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0; if (!l || (c < 0xc2 && c >= 0x80) || i + (uint32_t)l > n) return 0;
        for (int k = 1; k < l; k++) if ((b[i + k] & 0xc0) != 0x80) return 0;
        if (l == 3 && c == 0xe0 && b[i + 1] < 0xa0) return 0; if (l == 4 && (c > 0xf4 || (c == 0xf0 && b[i + 1] < 0x90) || (c == 0xf4 && b[i + 1] > 0x8f))) return 0;
        if (l == 3 && c == 0xed && b[i + 1] > 0x9f) return 0; i += (uint32_t)l;
    }
    return 1;
}
int charset_prescan(const uint8_t *b, uint32_t n, char *label, uint32_t cap) {
    if (n > 4096) n = 4096; uint32_t i = 0;
    while (i + 5 < n) {
        if (b[i] != '<') { i++; continue; }
        if (!strncmp((const char *)b + i, "<!--", 4)) { uint32_t j = i + 4; while (j + 3 <= n && memcmp(b + j, "-->", 3)) j++; i = j + 3; continue; }
        if (strncasecmp((const char *)b + i, "<meta", 5) || !(isspace(b[i + 5]) || b[i + 5] == '/')) { i++; continue; }
        uint32_t j = i + 5; char cs[256] = "", content[256] = "", he[256] = "";
        while (j < n && b[j] != '>') {
            while (j < n && (isspace(b[j]) || b[j] == '/')) j++; uint32_t ns = j; while (j < n && !isspace(b[j]) && b[j] != '=' && b[j] != '>' && b[j] != '/') j++;
            char nm[32]; uint32_t nl = j - ns; if (nl >= sizeof nm) nl = sizeof nm - 1; memcpy(nm, b + ns, nl); nm[nl] = 0;
            while (j < n && isspace(b[j])) j++; char val[256]; uint32_t vl = 0;
            if (j < n && b[j] == '=') { j++; while (j < n && isspace(b[j])) j++; if (j < n && (b[j] == '"' || b[j] == '\'')) { char q = (char)b[j++]; while (j < n && b[j] != (uint8_t)q) { if (vl < 255) val[vl++] = (char)b[j]; j++; } if (j < n) j++; } else while (j < n && !isspace(b[j]) && b[j] != '>') { if (vl < 255) val[vl++] = (char)b[j]; j++; } }
            val[vl] = 0;
            if (!strcasecmp(nm, "charset")) snprintf(cs, sizeof cs, "%s", val); else if (!strcasecmp(nm, "content")) snprintf(content, sizeof content, "%s", val); else if (!strcasecmp(nm, "http-equiv")) snprintf(he, sizeof he, "%s", val);
        }
        if (cs[0]) { snprintf(label, cap, "%s", cs); return 1; }
        if (!strcasecmp(he, "content-type")) { for (char *p = content; *p; p++) if (!strncasecmp(p, "charset", 7)) { p += 7; while (*p == ' ') p++; if (*p == '=') { p++; while (*p == ' ') p++; snprintf(label, cap, "%s", p); return 1; } } }
        i = j;
    }
    return 0;
}
int charset_decode_page(const uint8_t *b, uint32_t n, const char *http_charset, strbuf *o, char *used) {
    char lab[64] = ""; const char *name = "utf-8"; int be = 0;
    if (n >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) { b += 3; n -= 3; goto utf8; }
    if (n >= 2 && b[0] == 0xff && b[1] == 0xfe) { name = "UTF-16LE"; if (used) strcpy(used, name); return enc_decode(b, n, ENC_UTF16LE, o); }
    if (n >= 2 && b[0] == 0xfe && b[1] == 0xff) { name = "UTF-16BE"; if (used) strcpy(used, name); return enc_decode(b, n, ENC_UTF16BE, o); }
    if (http_charset && charset_known(http_charset)) snprintf(lab, sizeof lab, "%s", http_charset);
    else if (!charset_prescan(b, n, lab, sizeof lab) || !charset_known(lab)) lab[0] = 0;
    if (!lab[0]) { if (valid_utf8(b, n)) goto utf8; snprintf(lab, sizeof lab, "windows-1252"); }
    if (is_utf8_label(lab)) goto utf8;
    if (is_utf16_label(lab, &be)) {  if (http_charset) { if (used) snprintf(used, 32, "UTF-16%s", be ? "BE" : "LE"); return enc_decode(b, n, be ? ENC_UTF16BE : ENC_UTF16LE, o); } goto utf8; }
    if (mb_label(lab)) { if (used) { const char *cn = charset_name(lab); char nn[48]; norm(lab, nn, sizeof nn); snprintf(used, 32, "%.31s", cn ? cn : nn); } return decode_mb(b, n, mb_label(lab), o); }
    { const uint16_t *t = table_for(lab); if (!t) t = table_for("windows-1252"); if (used) { const char *cn = charset_name(lab); char nn[48]; norm(lab, nn, sizeof nn); snprintf(used, 32, "%.31s", cn ? cn : nn); } return decode_sb(b, n, t, o); }
utf8:
    if (used) strcpy(used, "UTF-8");
    return enc_utf8_decode(b, n, o);
}

const char *charset_name(const char *label) {
    char n[64]; size_t k = 0; const char *e = label + strlen(label);
    while (*label == ' ' || *label == '\t' || *label == '\n' || *label == '\f' || *label == '\r') label++;
    while (e > label && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\f' || e[-1] == '\r')) e--;
    if (e - label >= (long)sizeof n) return 0;
    for (; label < e; label++) n[k++] = (*label >= 'A' && *label <= 'Z') ? (char)(*label + 32) : *label;
    n[k] = 0;
    size_t lo = 0, hi = sizeof cs_names / sizeof *cs_names;
    while (lo < hi) { size_t m = (lo + hi) / 2; int c = strcmp(n, cs_names[m].label); if (!c) return cs_names[m].name; if (c < 0) hi = m; else lo = m + 1; }
    return 0;
}
static int put_any(strbuf *o, uint32_t cp) {
    if (cp < 0x10000) return put_cp(o, cp);
    char t[4] = { (char)(0xf0 | cp >> 18), (char)(0x80 | ((cp >> 12) & 63)), (char)(0x80 | ((cp >> 6) & 63)), (char)(0x80 | (cp & 63)) };
    return strbuf_append(o, t, 4);
}
static uint32_t decode_utf8_whatwg(const uint8_t *b, uint32_t n, int stream, strbuf *o, int *errors) {
    uint32_t i = 0, run = 0;
    while (i < n) {
        uint8_t c = b[i];
        if (c < 0x80) { i++; run++; continue; }
        if (run) { strbuf_append(o, b + i - run, run); run = 0; }
        uint32_t need, cp, lo = 0x80, hi = 0xbf;
        if (c >= 0xc2 && c <= 0xdf) { need = 1; cp = c & 0x1f; }
        else if (c >= 0xe0 && c <= 0xef) { need = 2; cp = c & 0xf; if (c == 0xe0) lo = 0xa0; if (c == 0xed) hi = 0x9f; }
        else if (c >= 0xf0 && c <= 0xf4) { need = 3; cp = c & 7; if (c == 0xf0) lo = 0x90; if (c == 0xf4) hi = 0x8f; }
        else { put_cp(o, 0xfffd); (*errors)++; i++; continue; }
        uint32_t k = 1;
        for (; k <= need && i + k < n; k++) {
            uint8_t t = b[i + k]; if (t < lo || t > hi) break;
            cp = (cp << 6) | (t & 63); lo = 0x80; hi = 0xbf;
        }
        if (k > need) { put_any(o, cp); i += k; continue; }
        if (i + k >= n && stream) return i;
        put_cp(o, 0xfffd); (*errors)++; i += k;
    }
    if (run) strbuf_append(o, b + n - run, run);
    return n;
}
static uint32_t decode_utf16_whatwg(const uint8_t *b, uint32_t n, int be, int stream, strbuf *o, int *errors) {
    uint32_t i = 0;
    while (i + 1 < n) {
        uint32_t u = be ? (uint32_t)b[i] << 8 | b[i + 1] : (uint32_t)b[i + 1] << 8 | b[i];
        if (u >= 0xd800 && u <= 0xdbff) {
            if (i + 3 >= n) { if (stream) return i; put_cp(o, 0xfffd); (*errors)++; i += 2; continue; }
            uint32_t v = be ? (uint32_t)b[i + 2] << 8 | b[i + 3] : (uint32_t)b[i + 3] << 8 | b[i + 2];
            if (v >= 0xdc00 && v <= 0xdfff) { put_any(o, 0x10000 + ((u - 0xd800) << 10) + (v - 0xdc00)); i += 4; continue; }
            put_cp(o, 0xfffd); (*errors)++; i += 2; continue;
        }
        if (u >= 0xdc00 && u <= 0xdfff) { put_cp(o, 0xfffd); (*errors)++; i += 2; continue; }
        put_cp(o, u); i += 2;
    }
    if (i < n) { if (stream) return i; put_cp(o, 0xfffd); (*errors)++; i = n; }
    return n;
}
uint32_t charset_decode_as(const uint8_t *b, uint32_t n, const char *name, int stream, strbuf *o, int *errors) {
    *errors = 0;
    if (!strcmp(name, "UTF-8")) return decode_utf8_whatwg(b, n, stream, o, errors);
    if (!strcmp(name, "UTF-16LE")) return decode_utf16_whatwg(b, n, 0, stream, o, errors);
    if (!strcmp(name, "UTF-16BE")) return decode_utf16_whatwg(b, n, 1, stream, o, errors);
    if (!strcmp(name, "x-user-defined")) { for (uint32_t i = 0; i < n; i++) put_cp(o, b[i] < 0x80 ? b[i] : 0xf700u + b[i]); return n; }
    if (!strcmp(name, "replacement")) { if (n) { put_cp(o, 0xfffd); (*errors)++; } return n; }
    uint32_t keep = 0, start = o->len;
    if (mb_label(name)) {
        if (stream && strcmp(name, "ISO-2022-JP")) { uint32_t j = n; while (j > 0 && b[j - 1] >= 0x80) j--; if ((n - j) & 1) keep = 1; }
        decode_mb(b, n - keep, mb_label(name), o);
    } else {
        const uint16_t *t = table_for(name); if (!t) return 0;
        decode_sb(b, n, t, o);
    }
    const char *s = strbuf_cstr(o);
    for (uint32_t i = start; i + 2 < o->len; i++) if ((uint8_t)s[i] == 0xef && (uint8_t)s[i + 1] == 0xbf && (uint8_t)s[i + 2] == 0xbd) (*errors)++;
    return n - keep;
}
