#include "es3_int.h"
#include "../platform/platform.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define MSDAY 86400000.0

static double day(double t) { return floor(t / MSDAY); }
static double tod(double t) { double r = fmod(t, MSDAY); return r < 0 ? r + MSDAY : r; }
static double day_from_year(double y) { return 365 * (y - 1970) + floor((y - 1969) / 4) - floor((y - 1901) / 100) + floor((y - 1601) / 400); }
static int leap(double y) { return fmod(y, 4) == 0 && (fmod(y, 100) != 0 || fmod(y, 400) == 0); }
static double year_of(double t) {
    double y = floor(t / (MSDAY * 365.2425)) + 1970;
    while (day_from_year(y) * MSDAY > t) y--;
    while (day_from_year(y + 1) * MSDAY <= t) y++;
    return y;
}
static const int cum[2][13] = { { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 }, { 0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335, 366 } };
static void decompose(double t, double c[8]) {
    double y = year_of(t), d = day(t) - day_from_year(y); int l = leap(y), m = 0;
    while (d >= cum[l][m + 1]) m++;
    double r = tod(t);
    c[0] = y; c[1] = m; c[2] = d - cum[l][m] + 1;
    c[3] = floor(r / 3600000); c[4] = fmod(floor(r / 60000), 60); c[5] = fmod(floor(r / 1000), 60); c[6] = fmod(r, 1000);
    double wd = fmod(day(t) + 4, 7); c[7] = wd < 0 ? wd + 7 : wd;
}
static double make_day(double y, double m, double d) {
    if (!isfinite(y) || !isfinite(m) || !isfinite(d)) return NAN;
    y = trunc(y); m = trunc(m); d = trunc(d);
    double ym = y + floor(m / 12), mn = fmod(m, 12); if (mn < 0) mn += 12;
    if (fabs(ym) > 400000) return NAN;
    return day_from_year(ym) + cum[leap(ym)][(int)mn] + d - 1;
}
static double make_time(double h, double mi, double s, double ms) {
    if (!isfinite(h) || !isfinite(mi) || !isfinite(s) || !isfinite(ms)) return NAN;
    return trunc(h) * 3600000 + trunc(mi) * 60000 + trunc(s) * 1000 + trunc(ms);
}
static double time_clip(double t) { if (!isfinite(t) || fabs(t) > 8.64e15) return NAN; return trunc(t) + 0.0; }
static double local_time(double t) { return t + plat_tz_offset_ms(t); }
static double utc_time(double t) { double o = plat_tz_offset_ms(t); return t - plat_tz_offset_ms(t - o); }

static const char *DN[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *MN[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

static int ci_ncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) { int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b); if (x != y) return x - y; if (!x) return 0; }
    return 0;
}
#define strcasecmp(a, b) ci_ncmp((a), (b), 64)
#define strncasecmp(a, b, n) ci_ncmp((a), (b), (n))
static int mon_idx(const char *s) { for (int i = 0; i < 12; i++) if (!strncasecmp(s, MN[i], 3)) return i; return -1; }
static double parse_date(const char *s) {
    int y, mo = 1, d = 1, h = 0, mi = 0, sec = 0, ms = 0, n = 0;
    if (sscanf(s, "%4d%n", &y, &n) == 1 && n == 4 && (s[4] == '-' || s[4] == 0 || s[4] == 'T')) {
        const char *p = s + 4; int have_time = 0, utc_default = 1;
        if (*p == '-') { if (sscanf(p, "-%2d%n", &mo, &n) != 1) return NAN; p += n; if (*p == '-') { if (sscanf(p, "-%2d%n", &d, &n) != 1) return NAN; p += n; } }
        if (*p == 'T' || *p == ' ') {
            p++; if (sscanf(p, "%2d:%2d%n", &h, &mi, &n) != 2) return NAN; p += n; have_time = 1;
            if (*p == ':') { if (sscanf(p, ":%2d%n", &sec, &n) != 1) return NAN; p += n; if (*p == '.') { p++; int digs = 0; double f = 0, sc = 100; while (*p >= '0' && *p <= '9') { if (digs < 3) { f += (*p - '0') * sc; sc /= 10; } digs++; p++; } ms = (int)f; } }
            utc_default = 0;
        }
        double off = 0; int has_off = 0;
        if (*p == 'Z' || *p == 'z') { has_off = 1; p++; }
        else if ((*p == '+' || *p == '-') && have_time) {
            int sg = *p == '-' ? -1 : 1, hh, mm = 0; p++;
            if (sscanf(p, "%2d%n", &hh, &n) != 1) return NAN;
            p += n;
            if (*p == ':') p++;
            if (sscanf(p, "%2d%n", &mm, &n) == 1) p += n;
            off = sg * (hh * 60 + mm) * 60000.0; has_off = 1;
        }
        if (*p) return NAN;
        if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 24 || mi > 59 || sec > 59) return NAN;
        double t = make_day(y, mo - 1, d) * MSDAY + make_time(h, mi, sec, ms);
        if (has_off) return t - off;
        return utc_default ? t : utc_time(t);
    }
    int year = -1, month = -1, mday = -1, hh = -1, mm = 0, ss = 0, pm = -1, haveoff = 0; double off = 0;
    const char *p = s;
    while (*p) {
        if (isspace((unsigned char)*p) || *p == ',') { p++; continue; }
        if (*p == '(') { while (*p && *p != ')') p++; if (*p) p++; continue; }
        if (isalpha((unsigned char)*p)) {
            char w[16]; int k = 0; while (isalpha((unsigned char)*p) && k < 15) w[k++] = *p++; w[k] = 0; while (isalpha((unsigned char)*p)) p++;
            if (!strcasecmp(w, "am")) pm = 0; else if (!strcasecmp(w, "pm")) pm = 1;
            else if (!strcasecmp(w, "gmt") || !strcasecmp(w, "utc") || !strcasecmp(w, "ut") || !strcasecmp(w, "z")) { haveoff = 1; off = 0; }
            else if (!strcasecmp(w, "est")) { haveoff = 1; off = -5 * 3600000.0; } else if (!strcasecmp(w, "edt")) { haveoff = 1; off = -4 * 3600000.0; }
            else if (!strcasecmp(w, "cst")) { haveoff = 1; off = -6 * 3600000.0; } else if (!strcasecmp(w, "cdt")) { haveoff = 1; off = -5 * 3600000.0; }
            else if (!strcasecmp(w, "mst")) { haveoff = 1; off = -7 * 3600000.0; } else if (!strcasecmp(w, "mdt")) { haveoff = 1; off = -6 * 3600000.0; }
            else if (!strcasecmp(w, "pst")) { haveoff = 1; off = -8 * 3600000.0; } else if (!strcasecmp(w, "pdt")) { haveoff = 1; off = -7 * 3600000.0; }
            else if (k >= 3 && mon_idx(w) >= 0) month = mon_idx(w);
            continue;
        }
        if ((*p == '+' || *p == '-') && hh >= 0 && isdigit((unsigned char)p[1])) {
            int sg = *p == '-' ? -1 : 1, v, nn; p++; if (sscanf(p, "%d%n", &v, &nn) != 1) return NAN; p += nn;
            if (*p == ':') { int m2; p++; if (sscanf(p, "%d%n", &m2, &nn) == 1) { p += nn; v = v * 100 + m2; } }
            off = sg * ((v / 100) * 60 + v % 100) * 60000.0; haveoff = 1; continue;
        }
        if (isdigit((unsigned char)*p)) {
            int v, nn; if (sscanf(p, "%d%n", &v, &nn) != 1) return NAN; const char *q = p + nn;
            if (*q == ':') { hh = v; p = q + 1; if (sscanf(p, "%d%n", &mm, &nn) != 1) return NAN; p += nn; if (*p == ':') { p++; if (sscanf(p, "%d%n", &ss, &nn) == 1) p += nn; } continue; }
            if (*q == '/') { int a2, b2; p = q + 1; if (sscanf(p, "%d%n", &a2, &nn) != 1) return NAN; p += nn; month = v - 1; mday = a2; if (*p == '/') { p++; if (sscanf(p, "%d%n", &b2, &nn) == 1) { p += nn; year = b2; } } continue; }
            p = q;
            if (mday < 0 && v >= 1 && v <= 31 && nn <= 2) mday = v; else if (year < 0) year = v; else return NAN;
            continue;
        }
        p++;
    }
    if (year < 0 || month < 0 || mday < 0) return NAN;
    if (year < 50) year += 2000; else if (year < 100) year += 1900;
    if (hh < 0) hh = 0;
    if (pm == 1 && hh < 12) hh += 12; else if (pm == 0 && hh == 12) hh = 0;
    double t = make_day(year, month, mday) * MSDAY + make_time(hh, mm, ss, 0);
    return haveoff ? t - off : utc_time(t);
}

static void fmt_tz(double t, char *b, size_t cap) { double o = plat_tz_offset_ms(t) / 60000; int m = (int)fabs(o); snprintf(b, cap, "GMT%c%02d%02d", o < 0 ? '-' : '+', m / 60, m % 60); }
static jstr *fmt_date(JS *J, double t, int kind) {
    if (t != t) return js_str_ascii(J, "Invalid Date");
    char b[128], tz[16]; double c[8]; int utc = kind == 3;
    decompose(utc ? t : local_time(t), c); fmt_tz(t, tz, sizeof tz);
    int wd = (int)c[7], mo = (int)c[1], yr = (int)c[0];
    switch (kind) {
    case 0: snprintf(b, sizeof b, "%s %s %02d %04d %02d:%02d:%02d %s", DN[wd], MN[mo], (int)c[2], yr, (int)c[3], (int)c[4], (int)c[5], tz); break;
    case 1: snprintf(b, sizeof b, "%s %s %02d %04d", DN[wd], MN[mo], (int)c[2], yr); break;
    case 2: snprintf(b, sizeof b, "%02d:%02d:%02d %s", (int)c[3], (int)c[4], (int)c[5], tz); break;
    case 3: snprintf(b, sizeof b, "%s, %02d %s %04d %02d:%02d:%02d GMT", DN[wd], (int)c[2], MN[mo], yr, (int)c[3], (int)c[4], (int)c[5]); break;
    case 4: snprintf(b, sizeof b, "%d/%d/%d %d:%02d:%02d %s", mo + 1, (int)c[2], yr, (int)c[3] % 12 ? (int)c[3] % 12 : 12, (int)c[4], (int)c[5], c[3] >= 12 ? "PM" : "AM"); break;
    case 5: snprintf(b, sizeof b, "%d/%d/%d", mo + 1, (int)c[2], yr); break;
    default: snprintf(b, sizeof b, "%d:%02d:%02d %s", (int)c[3] % 12 ? (int)c[3] % 12 : 12, (int)c[4], (int)c[5], c[3] >= 12 ? "PM" : "AM"); break;
    }
    return js_str_ascii(J, b);
}

static int this_date(JS *J, jv self, jobj **o) {
    if (!jv_isobj(self) || jv_obj(self)->cls != C_DATE) return js_throw(J, 4, "Date.prototype method called on incompatible receiver");
    *o = jv_obj(self); return 0;
}
static double args_to_time(JS *J, int argc, jv *argv, int *err) {
    double v[7] = { 0, 0, 1, 0, 0, 0, 0 };
    for (int i = 0; i < argc && i < 7; i++) { if (js_to_number(J, argv[i], &v[i])) { *err = 1; return 0; } }
    if (v[0] == v[0] && trunc(v[0]) >= 0 && trunc(v[0]) <= 99) v[0] = 1900 + trunc(v[0]);
    return make_day(v[0], v[1], v[2]) * MSDAY + make_time(v[3], v[4], v[5], v[6]);
}
NATIVE(date_ctor) {
    if (!J->constructing) { *ret = jv_fromstr(fmt_date(J, floor(plat_wall_ms()), 0)); return 0; }
    jobj *o = jv_obj(self); o->cls = C_DATE; double t;
    if (argc == 0) t = floor(plat_wall_ms());
    else if (argc == 1) {
        jv p; if (js_to_primitive(J, argv[0], 0, &p)) return 1;
        if (jv_isstr(p)) { char b[200]; uint32_t l = js_str_to_utf8(jv_str(p), b, sizeof b - 1); b[l < sizeof b - 1 ? l : sizeof b - 1] = 0; t = parse_date(b); }
        else { double d; if (js_to_number(J, p, &d)) return 1; t = time_clip(d); }
    } else { int err = 0; t = args_to_time(J, argc, argv, &err); if (err) return 1; t = time_clip(utc_time(t)); }
    o->prim = jv_num(t); *ret = self; return 0;
}
NATIVE(date_toISOString) {
    (void)argc; (void)argv; jobj *o; if (this_date(J, self, &o)) return 1;
    double t = jv_dbl(o->prim), c[8];
    if (t != t) return js_throw(J, 1, "Invalid time value");
    decompose(t, c);
    char b[48], y[16]; int yr = (int)c[0];
    if (yr >= 0 && yr <= 9999) snprintf(y, sizeof y, "%04d", yr); else snprintf(y, sizeof y, "%c%06d", yr < 0 ? '-' : '+', yr < 0 ? -yr : yr);
    snprintf(b, sizeof b, "%s-%02d-%02dT%02d:%02d:%02d.%03dZ", y, (int)c[1] + 1, (int)c[2], (int)c[3], (int)c[4], (int)c[5], (int)c[6]);
    *ret = jv_fromstr(js_str_ascii(J, b)); return 0;
}
NATIVE(date_toJSON) {
    (void)argc; (void)argv; jobj *o; if (js_to_object(J, self, &o)) return 1;
    js_push(J, jv_fromobj(o));
    jv p, f; if (js_to_primitive(J, jv_fromobj(o), 1, &p)) return 1;
    if (jv_isnum(p) && !isfinite(jv_dbl(p))) { *ret = JV_NULL; js_pop(J, 1); return 0; }
    if (js_get(J, o, js_intern_cstr(J, "toISOString"), &f)) return 1;
    int e = js_call(J, f, jv_fromobj(o), 0, 0, ret);
    js_pop(J, 1); return e;
}
NATIVE(date_parse) { (void)self; (void)argc; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1; char b[200]; uint32_t l = js_str_to_utf8(s, b, sizeof b - 1); b[l < sizeof b - 1 ? l : sizeof b - 1] = 0; *ret = jv_num(parse_date(b)); return 0; }
NATIVE(date_UTC) { (void)self; int err = 0; double t = args_to_time(J, argc, argv, &err); if (err) return 1; *ret = jv_num(time_clip(t)); return 0; }
NATIVE(date_now) { (void)self; (void)argc; (void)argv; (void)J; *ret = jv_num(floor(plat_wall_ms())); return 0; }
NATIVE(date_getTime) { (void)argc; (void)argv; jobj *o; if (this_date(J, self, &o)) return 1; *ret = o->prim; return 0; }
NATIVE(date_setTime) { jobj *o; double d; if (this_date(J, self, &o) || js_to_number(J, ARG(0), &d)) return 1; o->prim = jv_num(time_clip(d)); *ret = o->prim; return 0; }
NATIVE(date_getTimezoneOffset) { (void)argc; (void)argv; jobj *o; if (this_date(J, self, &o)) return 1; double t = jv_dbl(o->prim); *ret = jv_num(t != t ? NAN : -plat_tz_offset_ms(t) / 60000); return 0; }
static int fmt_native(JS *J, jv self, int kind, jv *ret) { jobj *o; if (this_date(J, self, &o)) return 1; *ret = jv_fromstr(fmt_date(J, jv_dbl(o->prim), kind)); return 0; }
#define FMT(name, k) NATIVE(date_##name) { (void)argc; (void)argv; return fmt_native(J, self, k, ret); }
FMT(toString, 0) FMT(toDateString, 1) FMT(toTimeString, 2) FMT(toUTCString, 3) FMT(toLocaleString, 4) FMT(toLocaleDateString, 5) FMT(toLocaleTimeString, 6)

static int get_comp(JS *J, jv self, int idx, int utc, jv *ret) {
    jobj *o; if (this_date(J, self, &o)) return 1;
    double t = jv_dbl(o->prim), c[8]; if (t != t) { *ret = jv_num(NAN); return 0; }
    decompose(utc ? t : local_time(t), c); *ret = jv_num(idx == 8 ? c[0] - 1900 : c[idx]); return 0;
}
#define GET(name, idx, utc) NATIVE(date_##name) { (void)argc; (void)argv; return get_comp(J, self, idx, utc, ret); }
GET(getFullYear, 0, 0) GET(getUTCFullYear, 0, 1) GET(getMonth, 1, 0) GET(getUTCMonth, 1, 1) GET(getDate, 2, 0) GET(getUTCDate, 2, 1)
GET(getHours, 3, 0) GET(getUTCHours, 3, 1) GET(getMinutes, 4, 0) GET(getUTCMinutes, 4, 1) GET(getSeconds, 5, 0) GET(getUTCSeconds, 5, 1)
GET(getMilliseconds, 6, 0) GET(getUTCMilliseconds, 6, 1) GET(getDay, 7, 0) GET(getUTCDay, 7, 1) GET(getYear, 8, 0)
static int set_comp(JS *J, jv self, int start, int maxargs, int utc, int argc, jv *argv, jv *ret) {
    jobj *o; if (this_date(J, self, &o)) return 1;
    double t = jv_dbl(o->prim), c[8], a[4]; int n = argc < maxargs ? argc : maxargs;
    for (int i = 0; i < n; i++) if (js_to_number(J, argv[i], &a[i])) return 1;
    if (t != t) { if (start != 0) { *ret = jv_num(NAN); return 0; } t = 0; }
    decompose(utc ? t : local_time(t), c);
    if (!n) { o->prim = jv_num(NAN); *ret = o->prim; return 0; }
    for (int i = 0; i < n; i++) c[start + i] = a[i];
    double nt = make_day(c[0], c[1], c[2]) * MSDAY + make_time(c[3], c[4], c[5], c[6]);
    o->prim = jv_num(time_clip(utc ? nt : utc_time(nt))); *ret = o->prim; return 0;
}
#define SET(name, st, mx, utc) NATIVE(date_##name) { return set_comp(J, self, st, mx, utc, argc, argv, ret); }
SET(setMilliseconds, 6, 1, 0) SET(setUTCMilliseconds, 6, 1, 1) SET(setSeconds, 5, 2, 0) SET(setUTCSeconds, 5, 2, 1)
SET(setMinutes, 4, 3, 0) SET(setUTCMinutes, 4, 3, 1) SET(setHours, 3, 4, 0) SET(setUTCHours, 3, 4, 1) SET(setDate, 2, 1, 0) SET(setUTCDate, 2, 1, 1)
SET(setMonth, 1, 2, 0) SET(setUTCMonth, 1, 2, 1) SET(setFullYear, 0, 3, 0) SET(setUTCFullYear, 0, 3, 1)
NATIVE(date_setYear) { double y; if (js_to_number(J, ARG(0), &y)) return 1; if (y >= 0 && y <= 99) y += 1900; jv a = jv_num(y); return set_comp(J, self, 0, 1, 0, 1, &a, ret); }

void js_init_date(JS *J) {
    J->dateproto = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *c = js_func_native(J, "Date", date_ctor, 7); c->ext = 1;
    js_define(J, c, J->a_prototype, jv_fromobj(J->dateproto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, J->dateproto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, "Date", jv_fromobj(c), PF_DONTENUM);
    js_define_native(J, c, "parse", date_parse, 1); js_define_native(J, c, "UTC", date_UTC, 7); js_define_native(J, c, "now", date_now, 0);
    jobj *P = J->dateproto;
    #define DM(n, a) js_define_native(J, P, #n, date_##n, a)
    DM(toString, 0); DM(toDateString, 0); DM(toTimeString, 0); DM(toUTCString, 0); DM(toLocaleString, 0); DM(toLocaleDateString, 0); DM(toLocaleTimeString, 0);
    DM(toISOString, 0); DM(toJSON, 1);
    js_define_native(J, P, "toGMTString", date_toUTCString, 0); js_define_native(J, P, "valueOf", date_getTime, 0);
    DM(getTime, 0); DM(getFullYear, 0); DM(getUTCFullYear, 0); DM(getMonth, 0); DM(getUTCMonth, 0); DM(getDate, 0); DM(getUTCDate, 0); DM(getDay, 0); DM(getUTCDay, 0);
    DM(getHours, 0); DM(getUTCHours, 0); DM(getMinutes, 0); DM(getUTCMinutes, 0); DM(getSeconds, 0); DM(getUTCSeconds, 0); DM(getMilliseconds, 0); DM(getUTCMilliseconds, 0);
    DM(getTimezoneOffset, 0); DM(getYear, 0); DM(setTime, 1); DM(setMilliseconds, 1); DM(setUTCMilliseconds, 1); DM(setSeconds, 2); DM(setUTCSeconds, 2);
    DM(setMinutes, 3); DM(setUTCMinutes, 3); DM(setHours, 4); DM(setUTCHours, 4); DM(setDate, 1); DM(setUTCDate, 1); DM(setMonth, 2); DM(setUTCMonth, 2);
    DM(setFullYear, 3); DM(setUTCFullYear, 3); DM(setYear, 1);
}
