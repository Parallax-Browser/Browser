#include "svg.h"
#include "image.h"
#include "../core/mem.h"
#include <stdlib.h>
#include <string.h>

#define MAX_PIXELS (64u * 1024 * 1024)
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t be16(const uint8_t *p) { return p[0] << 8 | p[1]; }

static int sniff_raster(const uint8_t *b, uint32_t n) {
    if (n >= 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) return IMG_PNG;
    if (n >= 6 && (!memcmp(b, "GIF87a", 6) || !memcmp(b, "GIF89a", 6))) return IMG_GIF;
    if (n >= 3 && b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) return IMG_JPEG;
    if (n >= 26 && b[0] == 'B' && b[1] == 'M') return IMG_BMP;
    return 0;
}
void img_free(image *im) { free(im->px); free(im->delay_cs); memset(im, 0, sizeof *im); }

typedef struct { const uint8_t *s; size_t n, pos; uint64_t bb; int bc; uint8_t *o; size_t on, ocap; int err; } inf;
#define FB 9
typedef struct { uint16_t cnt[16], sym[288], fast[1 << FB]; } huff;
static inline void inf_need(inf *z, int n) { while (z->bc < n && z->pos < z->n) { z->bb |= (uint64_t)z->s[z->pos++] << z->bc; z->bc += 8; } }
static int inf_bits(inf *z, int n) {
    inf_need(z, n); if (z->bc < n) { z->err = 1; return 0; }
    int v = (int)(z->bb & ((1u << n) - 1)); z->bb >>= n; z->bc -= n; return v;
}
static void huff_build(huff *h, const uint8_t *len, int n) {
    uint16_t off[16]; memset(h->cnt, 0, sizeof h->cnt); memset(h->fast, 0, sizeof h->fast);
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    h->cnt[0] = 0; off[1] = 0; for (int i = 1; i < 15; i++) off[i + 1] = (uint16_t)(off[i] + h->cnt[i]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (uint16_t)i;
    uint32_t code = 0, idx = 0;
    for (int l = 1; l <= 15; l++) { code = (code + (l > 1 ? h->cnt[l - 1] : 0u)) << (l > 1); if (code + h->cnt[l] > (1u << l)) return; }
    code = 0;
    for (int l = 1; l <= FB; l++) {
        for (uint32_t k = 0; k < h->cnt[l]; k++, code++) {
            uint32_t rev = 0; for (int b = 0; b < l; b++) rev |= ((code >> b) & 1u) << (l - 1 - b);
            for (uint32_t j = rev; j < (1u << FB); j += 1u << l) h->fast[j] = (uint16_t)(l << 9 | h->sym[idx + k]);
        }
        idx += h->cnt[l]; code <<= 1;
    }
}
static int huff_dec(inf *z, const huff *h) {
    inf_need(z, 15);
    uint32_t e = h->fast[z->bb & ((1u << FB) - 1)];
    if (e && (int)(e >> 9) <= z->bc) { z->bb >>= e >> 9; z->bc -= (int)(e >> 9); return (int)(e & 511); }
    int code = 0, first = 0, index = 0;
    for (int l = 1; l <= 15; l++) {
        code |= inf_bits(z, 1); if (z->err) return -1;
        int c = h->cnt[l];
        if (code - c < first) return h->sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    z->err = 1; return -1;
}
static int inf_room(inf *z, size_t need) {
    if (z->on + need <= z->ocap) return 1;
    size_t nc = z->ocap ? z->ocap : 65536; while (nc < z->on + need) nc *= 2;
    uint8_t *p = realloc(z->o, nc); if (!p) { z->err = 1; return 0; } z->o = p; z->ocap = nc; return 1;
}
static const uint16_t lbase[] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t lext[] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t dbase[] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t dext[] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
static int inflate_codes(inf *z, const huff *lh, const huff *dh, size_t limit) {
    for (;;) {
        int s = huff_dec(z, lh); if (s < 0) return 0;
        if (s < 256) { if (z->on >= limit) { z->err = 1; return 0; } if (!inf_room(z, 1)) return 0; z->o[z->on++] = (uint8_t)s; }
        else if (s == 256) return 1;
        else {
            s -= 257; if (s >= 29) { z->err = 1; return 0; }
            int len = lbase[s] + inf_bits(z, lext[s]); int ds = huff_dec(z, dh); if (ds < 0 || ds >= 30) { z->err = 1; return 0; }
            size_t dist = (size_t)dbase[ds] + (size_t)inf_bits(z, dext[ds]); if (z->err || dist > z->on) { z->err = 1; return 0; }
            if (z->on + (size_t)len > limit) { z->err = 1; return 0; }
            if (!inf_room(z, (size_t)len)) return 0;
            uint8_t *d = z->o + z->on, *src = d - dist; for (int i = 0; i < len; i++) d[i] = src[i];
            z->on += (size_t)len;
        }
    }
}
static uint8_t *inflate_buf(const uint8_t *s, size_t n, int zlib, size_t limit, size_t *outn) {
    inf z; memset(&z, 0, sizeof z); z.s = s; z.n = n; if (zlib) { if (n < 2) return 0; z.pos = 2; if (s[1] & 0x20) z.pos += 4; }
    int last;
    do {
        last = inf_bits(&z, 1); int type = inf_bits(&z, 2); if (z.err) break;
        if (type == 0) {
            z.pos -= (size_t)(z.bc / 8); z.bb = 0; z.bc = 0; if (z.pos + 4 > z.n) { z.err = 1; break; }
            unsigned len = le16(z.s + z.pos), nl = le16(z.s + z.pos + 2); z.pos += 4; if ((len ^ 0xffff) != nl || z.pos + len > z.n || z.on + len > limit) { z.err = 1; break; }
            if (!inf_room(&z, len)) break;
            memcpy(z.o + z.on, z.s + z.pos, len); z.on += len; z.pos += len;
        } else if (type == 1) {
            static huff lh, dh; static int init; if (!init) { uint8_t l[288]; int i = 0; for (; i < 144; i++) l[i] = 8; for (; i < 256; i++) l[i] = 9; for (; i < 280; i++) l[i] = 7; for (; i < 288; i++) l[i] = 8; huff_build(&lh, l, 288); uint8_t d[30]; memset(d, 5, 30); huff_build(&dh, d, 30); init = 1; }
            if (!inflate_codes(&z, &lh, &dh, limit)) break;
        } else if (type == 2) {
            int nlen = inf_bits(&z, 5) + 257, ndist = inf_bits(&z, 5) + 1, ncode = inf_bits(&z, 4) + 4; if (z.err || nlen > 286 || ndist > 30) { z.err = 1; break; }
            static const uint8_t ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
            uint8_t lens[320]; memset(lens, 0, sizeof lens);
            for (int i = 0; i < ncode; i++) lens[ord[i]] = (uint8_t)inf_bits(&z, 3);
            huff ch; huff_build(&ch, lens, 19); memset(lens, 0, sizeof lens);
            int i = 0;
            while (i < nlen + ndist) {
                int s2 = huff_dec(&z, &ch); if (s2 < 0) break;
                if (s2 < 16) lens[i++] = (uint8_t)s2;
                else { int rep, v = 0; if (s2 == 16) { if (!i) { z.err = 1; break; } v = lens[i - 1]; rep = 3 + inf_bits(&z, 2); } else if (s2 == 17) rep = 3 + inf_bits(&z, 3); else rep = 11 + inf_bits(&z, 7);
                    if (i + rep > nlen + ndist) { z.err = 1; break; } while (rep--) lens[i++] = (uint8_t)v; }
            }
            if (z.err) break;
            huff lh, dh; huff_build(&lh, lens, nlen); huff_build(&dh, lens + nlen, ndist);
            if (!inflate_codes(&z, &lh, &dh, limit)) break;
        } else { z.err = 1; break; }
    } while (!last && !z.err);
    if (z.err) { free(z.o); return 0; }
    *outn = z.on; if (!z.o) z.o = malloc(1); return z.o;
}

uint8_t *img_inflate(const uint8_t *s, size_t n, int zlib, size_t limit, size_t *outn) { return inflate_buf(s, n, zlib, limit, outn); }

static int paeth(int a, int b, int c) { int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c); return pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
static int png_hdr(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h) {
    if (n < 33 || memcmp(b + 12, "IHDR", 4)) return 0; *w = be32(b + 16); *h = be32(b + 20); return *w && *h && *w < 65536 && *h < 65536 && (uint64_t)*w * *h <= MAX_PIXELS;
}
static int png_decode(image *im, const uint8_t *b, uint32_t n) {
    uint32_t w, h; if (!png_hdr(b, n, &w, &h)) return 0;
    int depth = b[24], ct = b[25], inter = b[28]; if (b[26] != 0 || b[27] != 0 || inter > 1) return 0;
    int chans = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : ct == 6 ? 4 : 0; if (!chans) return 0;
    if (!((ct == 0 && (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)) || (ct == 3 && depth <= 8 && depth != 3 && depth != 5 && depth != 6 && depth != 7) || ((ct == 2 || ct == 4 || ct == 6) && (depth == 8 || depth == 16)))) return 0;
    uint8_t pal[256][4]; int npal = 0; uint8_t trns[6] = { 0 }; int has_trns = 0, ntrns = 0;
    for (int i = 0; i < 256; i++) { pal[i][0] = pal[i][1] = pal[i][2] = 0; pal[i][3] = 255; }
    uint8_t *idat = 0; size_t idn = 0, idcap = 0; uint32_t p = 8;
    while (p + 12 <= n) {
        uint32_t cl = be32(b + p); const uint8_t *t = b + p + 4, *d = b + p + 8; if (cl > n || p + 12 + cl > n) break;
        if (!memcmp(t, "PLTE", 4)) { npal = (int)(cl / 3); if (npal > 256) npal = 256; for (int i = 0; i < npal; i++) { pal[i][0] = d[3 * i]; pal[i][1] = d[3 * i + 1]; pal[i][2] = d[3 * i + 2]; } }
        else if (!memcmp(t, "tRNS", 4)) { has_trns = 1; if (ct == 3) { for (uint32_t i = 0; i < cl && i < 256; i++) pal[i][3] = d[i]; } else { ntrns = (int)(cl > 6 ? 6 : cl); memcpy(trns, d, (size_t)ntrns); } }
        else if (!memcmp(t, "IDAT", 4)) { if (idn + cl > idcap) { idcap = (idn + cl) * 2; uint8_t *q = realloc(idat, idcap); if (!q) { free(idat); return 0; } idat = q; } memcpy(idat + idn, d, cl); idn += cl; }
        else if (!memcmp(t, "IEND", 4)) break;
        p += 12 + cl;
    }
    if (!idn) { free(idat); return 0; }
    size_t bpp_bits = (size_t)chans * depth; size_t need = 0;
    static const int ax[7] = { 0, 4, 0, 2, 0, 1, 0 }, ay[7] = { 0, 0, 4, 0, 2, 0, 1 }, sx[7] = { 8, 8, 4, 4, 2, 2, 1 }, sy[7] = { 8, 8, 8, 4, 4, 2, 2 };
    int np = inter ? 7 : 1;
    for (int i = 0; i < np; i++) { uint32_t pw = inter ? (w - ax[i] + sx[i] - 1) / sx[i] : w, ph = inter ? (h - ay[i] + sy[i] - 1) / sy[i] : h; if (inter && (w <= (uint32_t)ax[i] || h <= (uint32_t)ay[i])) continue; need += (size_t)ph * (1 + (pw * bpp_bits + 7) / 8); }
    size_t rawn; uint8_t *raw = inflate_buf(idat, idn, 1, need + 16, &rawn); free(idat); if (!raw || rawn < need) { free(raw); return 0; }
    uint8_t *out = malloc((size_t)w * h * 4); if (!out) { free(raw); return 0; }
    size_t rp = 0; int bpp = (int)((bpp_bits + 7) / 8); int alpha = (ct == 4 || ct == 6 || has_trns);
    for (int pass = 0; pass < np; pass++) {
        if (inter && (w <= (uint32_t)ax[pass] || h <= (uint32_t)ay[pass])) continue;
        uint32_t pw = inter ? (w - ax[pass] + sx[pass] - 1) / sx[pass] : w, ph = inter ? (h - ay[pass] + sy[pass] - 1) / sy[pass] : h; size_t rb = (pw * bpp_bits + 7) / 8;
        uint8_t *prev = 0;
        for (uint32_t y = 0; y < ph; y++) {
            uint8_t ft = raw[rp++]; uint8_t *row = raw + rp; rp += rb;
            for (size_t i = 0; i < rb; i++) {
                int a = i >= (size_t)bpp ? row[i - bpp] : 0, up = prev ? prev[i] : 0, c = (prev && i >= (size_t)bpp) ? prev[i - bpp] : 0;
                switch (ft) { case 1: row[i] = (uint8_t)(row[i] + a); break; case 2: row[i] = (uint8_t)(row[i] + up); break; case 3: row[i] = (uint8_t)(row[i] + ((a + up) >> 1)); break; case 4: row[i] = (uint8_t)(row[i] + paeth(a, up, c)); break; default: break; }
            }
            for (uint32_t x = 0; x < pw; x++) {
                uint32_t ox = inter ? ax[pass] + x * sx[pass] : x, oy = inter ? ay[pass] + y * sy[pass] : y; uint8_t *o = out + ((size_t)oy * w + ox) * 4;
                unsigned s[4] = { 0, 0, 0, 0 };
                for (int ch = 0; ch < chans; ch++) {
                    size_t bit = ((size_t)x * chans + ch) * depth; unsigned v;
                    if (depth == 16) v = be16(row + bit / 8); else if (depth == 8) v = row[bit / 8]; else v = (row[bit / 8] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
                    s[ch] = v;
                }
                unsigned maxv = (1u << depth) - 1;
                #define SC(v) (depth == 16 ? (v) >> 8 : depth == 8 ? (v) : (ct == 3 ? (v) : (v) * 255 / maxv))
                if (ct == 3) { unsigned i = s[0]; o[0] = pal[i][0]; o[1] = pal[i][1]; o[2] = pal[i][2]; o[3] = pal[i][3]; }
                else if (ct == 0) { unsigned g = SC(s[0]); o[0] = o[1] = o[2] = (uint8_t)g; o[3] = 255; if (has_trns && ntrns >= 2 && s[0] == be16(trns)) o[3] = 0; }
                else if (ct == 4) { unsigned g = SC(s[0]); o[0] = o[1] = o[2] = (uint8_t)g; o[3] = (uint8_t)SC(s[1]); }
                else { o[0] = (uint8_t)SC(s[0]); o[1] = (uint8_t)SC(s[1]); o[2] = (uint8_t)SC(s[2]); o[3] = ct == 6 ? (uint8_t)SC(s[3]) : 255; if (ct == 2 && has_trns && ntrns >= 6 && s[0] == be16(trns) && s[1] == be16(trns + 2) && s[2] == be16(trns + 4)) o[3] = 0; }
            }
            prev = row;
        }
    }
    free(raw); im->w = w; im->h = h; im->nframes = 1; im->px = out; im->has_alpha = alpha; return 1;
}

static int gif_decode(image *im, const uint8_t *b, uint32_t n) {
    if (n < 13) return 0; uint32_t W = le16(b + 6), H = le16(b + 8); if (!W || !H || (uint64_t)W * H > MAX_PIXELS) return 0;
    uint32_t p = 13; uint8_t gct[256][3]; int ngct = 0; int bgi = b[11];
    if (b[10] & 0x80) { ngct = 2 << (b[10] & 7); if (p + 3u * ngct > n) return 0; for (int i = 0; i < ngct; i++) memcpy(gct[i], b + p + 3 * i, 3); p += 3u * ngct; }
    (void)bgi;
    size_t fsz = (size_t)W * H * 4; uint8_t *canvas = calloc(1, fsz), *prevc = 0; uint8_t *frames = 0; uint16_t *delays = 0; uint32_t nf = 0, cap = 0;
    int trans = -1, disp = 0, delay = 0, loop = 1; int lx = 0, ly = 0, lw = 0, lh = 0, ldisp = 0; int alpha = 0;
    if (!canvas) return 0;
    while (p < n) {
        uint8_t blk = b[p++];
        if (blk == 0x3b) break;
        if (blk == 0x21) {
            if (p >= n) break; uint8_t lab = b[p++];
            if (lab == 0xf9 && p + 5 < n && b[p] == 4) { disp = (b[p + 1] >> 2) & 7; delay = (int)le16(b + p + 2); trans = (b[p + 1] & 1) ? b[p + 4] : -1; }
            else if (lab == 0xff && p + 15 < n && b[p] == 11 && !memcmp(b + p + 1, "NETSCAPE2.0", 11) && b[p + 12] == 3 && b[p + 13] == 1) loop = (int)le16(b + p + 14) + 1;
            while (p < n && b[p]) p += (uint32_t)b[p] + 1; p++;
        } else if (blk == 0x2c) {
            if (p + 9 > n) break; int ix = (int)le16(b + p), iy = (int)le16(b + p + 2), iw = (int)le16(b + p + 4), ih = (int)le16(b + p + 6); int fl = b[p + 8]; p += 9;
            uint8_t lct[256][3]; uint8_t (*pal)[3] = gct; int np = ngct;
            if (fl & 0x80) { np = 2 << (fl & 7); if (p + 3u * np > n) break; for (int i = 0; i < np; i++) memcpy(lct[i], b + p + 3 * i, 3); p += 3u * np; pal = lct; }
            if (p >= n) break; int mcs = b[p++]; if (mcs < 1 || mcs > 11) break;
            uint8_t *data = malloc(n - p + 1); size_t dn = 0; if (!data) break;
            while (p < n && b[p]) { uint32_t l = b[p++]; if (p + l > n) l = n - p; memcpy(data + dn, b + p, l); dn += l; p += l; } p++;
            uint8_t *idx = malloc((size_t)iw * ih + 1); if (!idx) { free(data); break; } size_t on = 0, total = (size_t)iw * ih;
            { uint16_t prefix[4096]; uint8_t suffix[4096], stack[4097]; int clear = 1 << mcs, eoi = clear + 1, next = clear + 2, csz = mcs + 1, prev = -1; uint32_t bits = 0; int nb = 0; size_t dp = 0; uint8_t first = 0;
              for (int i = 0; i < clear; i++) { prefix[i] = 0; suffix[i] = (uint8_t)i; }
              while (on < total) {
                  while (nb < csz && dp < dn) { bits |= (uint32_t)data[dp++] << nb; nb += 8; }
                  if (nb < csz) break; int code = (int)(bits & ((1u << csz) - 1)); bits >>= csz; nb -= csz;
                  if (code == clear) { next = clear + 2; csz = mcs + 1; prev = -1; continue; }
                  if (code == eoi) break;
                  int cur = code, sp = 0;
                  if (prev < 0) { if (code >= clear) break; idx[on++] = (uint8_t)code; prev = code; first = (uint8_t)code; continue; }
                  if (code >= next) { if (code > next) break; stack[sp++] = first; cur = prev; }
                  while (cur >= clear) { if (sp >= 4096) break; stack[sp++] = suffix[cur]; cur = prefix[cur]; }
                  first = suffix[cur]; stack[sp++] = first;
                  while (sp && on < total) idx[on++] = stack[--sp];
                  if (next < 4096) { prefix[next] = (uint16_t)prev; suffix[next] = first; next++; if (next == (1 << csz) && csz < 12) csz++; }
                  prev = code;
              } }
            free(data);
            while (on < total) idx[on++] = 0;
            if (nf > 0) {
                if (ldisp == 2) { for (int y = ly; y < ly + lh && y < (int)H; y++) for (int x = lx; x < lx + lw && x < (int)W; x++) memset(canvas + ((size_t)y * W + x) * 4, 0, 4); }
                else if (ldisp == 3 && prevc) memcpy(canvas, prevc, fsz);
            }
            if (disp == 3) { if (!prevc) prevc = malloc(fsz); if (prevc) memcpy(prevc, canvas, fsz); }
            int rowmap[1]; (void)rowmap;
            for (int y = 0; y < ih; y++) {
                int sy_ = y; if (fl & 0x40) { int r = y, pass = 0, st[4] = { 8, 8, 4, 2 }, s0[4] = { 0, 4, 2, 1 }; int cnt[4]; for (int q = 0; q < 4; q++) cnt[q] = (ih - s0[q] + st[q] - 1) / st[q]; if (ih <= s0[3]) cnt[3] = 0; (void)cnt; while (pass < 4) { int c = ih > s0[pass] ? (ih - s0[pass] + st[pass] - 1) / st[pass] : 0; if (r < c) break; r -= c; pass++; } sy_ = s0[pass] + r * st[pass]; }
                int oy = iy + sy_; if (oy < 0 || oy >= (int)H) continue;
                for (int x = 0; x < iw; x++) { int ox = ix + x; if (ox < 0 || ox >= (int)W) continue; uint8_t c = idx[(size_t)y * iw + x]; if (c == trans) continue; uint8_t *o = canvas + ((size_t)oy * W + ox) * 4; if (c >= np) { o[0] = o[1] = o[2] = 0; } else { o[0] = pal[c][0]; o[1] = pal[c][1]; o[2] = pal[c][2]; } o[3] = 255; }
            }
            free(idx);
            if (trans >= 0) alpha = 1;
            if (nf + 1 > cap) { cap = cap ? cap * 2 : 4; uint8_t *q = realloc(frames, (size_t)cap * fsz); uint16_t *d2 = realloc(delays, cap * sizeof(uint16_t)); if (!q || !d2) { if (q) frames = q; if (d2) delays = d2; break; } frames = q; delays = d2; }
            if ((uint64_t)(nf + 1) * W * H > 2 * MAX_PIXELS) break;
            memcpy(frames + (size_t)nf * fsz, canvas, fsz); delays[nf] = (uint16_t)delay; nf++;
            lx = ix; ly = iy; lw = iw; lh = ih; ldisp = disp; trans = -1; disp = 0; delay = 0;
        } else break;
    }
    free(canvas); free(prevc);
    if (!nf) { free(frames); free(delays); return 0; }
    im->w = W; im->h = H; im->nframes = nf; im->px = frames; im->delay_cs = delays; im->loop = nf > 1 ? (loop ? loop - 1 : 0) : 1; im->has_alpha = alpha || 1; return 1;
}

typedef struct { uint8_t bits[17]; uint8_t val[256]; uint16_t mincode[17]; int32_t maxcode[18]; int16_t valptr[17]; uint16_t fast[512]; int ok; } jh;
typedef struct { int id, h, v, tq, td, ta; int bw, bh; int16_t *co; int dcpred; uint8_t *pl; int pw; } jc;
typedef struct {
    const uint8_t *s; uint32_t n, pos; uint64_t bb; int bc; int eobrun; int hit_marker;
    uint16_t q[4][64]; jh dc[4], ac[4]; jc c[4]; int nc, w, h, hmax, vmax, mcux, mcuy, prog, ri, adobe, k;
} jd;
static const uint8_t zz[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
static void jh_build(jh *h) {
    int code = 0, k = 0; for (int l = 1; l <= 16; l++) { h->valptr[l] = (int16_t)k; h->mincode[l] = (uint16_t)code; code += h->bits[l]; k += h->bits[l]; h->maxcode[l] = h->bits[l] ? code - 1 : -1; code <<= 1; } h->maxcode[17] = 0x7fffffff; h->ok = 1;
    memset(h->fast, 0, sizeof h->fast);
    for (int l = 1; l <= 9; l++) for (int i = 0; i < h->bits[l]; i++) { int c = (h->mincode[l] + i) << (9 - l), v = h->val[h->valptr[l] + i]; for (int j = 0; j < 1 << (9 - l) && c + j < 512; j++) h->fast[c + j] = (uint16_t)(l << 8 | v); }
}
static void j_fill(jd *d) {
    while (d->bc <= 56) {
        int b = 0; if (d->pos < d->n && !d->hit_marker) { b = d->s[d->pos++]; if (b == 0xff) { int b2 = d->pos < d->n ? d->s[d->pos] : 0xd9; if (b2 == 0) d->pos++; else { d->hit_marker = 1; d->pos--; b = 0; } } }
        d->bb = d->bb << 8 | (uint32_t)b; d->bc += 8;
    }
}
static int j_bits(jd *d, int n) { if (!n) return 0; if (d->bc < n) j_fill(d); d->bc -= n; return (int)(d->bb >> d->bc & ((1u << n) - 1)); }
static int j_bit(jd *d) { return j_bits(d, 1); }
static int j_huff(jd *d, const jh *h) {
    if (d->bc < 16) j_fill(d);
    unsigned f = h->fast[d->bb >> (d->bc - 9) & 511]; if (f) { d->bc -= (int)(f >> 8); return (int)(f & 255); }
    unsigned v = (unsigned)(d->bb >> (d->bc - 16) & 0xffff);
    for (int l = 10; l <= 16; l++) { int code = (int)(v >> (16 - l)); if (h->maxcode[l] >= 0 && code <= h->maxcode[l] && code >= h->mincode[l]) { d->bc -= l; return h->val[h->valptr[l] + code - h->mincode[l]]; } }
    return -1;
}
static int j_ext(int v, int t) { return t && v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }
static void j_restart(jd *d) {
    d->bc = 0; d->bb = 0; d->eobrun = 0; d->hit_marker = 0;
    while (d->pos + 1 < d->n && !(d->s[d->pos] == 0xff && d->s[d->pos + 1] >= 0xd0 && d->s[d->pos + 1] <= 0xd7)) { if (d->s[d->pos] == 0xff && d->s[d->pos + 1] != 0 && d->s[d->pos + 1] != 0xff) return; d->pos++; }
    if (d->pos + 1 < d->n) d->pos += 2;
    for (int i = 0; i < d->nc; i++) d->c[i].dcpred = 0;
}
#define FX(x) ((int32_t)((x) * 4096 + 0.5))
#define IDCT1(s0, s1, s2, s3, s4, s5, s6, s7)                                                                  \
    int32_t p1, p2, p3, p4, p5, t0, t1, t2, t3, x0, x1, x2, x3;                                                \
    p2 = s2; p3 = s6; p1 = (p2 + p3) * FX(0.5411961); t2 = p1 - p3 * FX(1.847759065); t3 = p1 + p2 * FX(0.765366865); \
    p2 = s0; p3 = s4; t0 = (p2 + p3) * 4096; t1 = (p2 - p3) * 4096;                                            \
    x0 = t0 + t3; x3 = t0 - t3; x1 = t1 + t2; x2 = t1 - t2;                                                    \
    t0 = s7; t1 = s5; t2 = s3; t3 = s1; p3 = t0 + t2; p4 = t1 + t3; p1 = t0 + t3; p2 = t1 + t2; p5 = (p3 + p4) * FX(1.175875602); \
    t0 = t0 * FX(0.298631336); t1 = t1 * FX(2.053119869); t2 = t2 * FX(3.072711026); t3 = t3 * FX(1.501321110); \
    p1 = p5 - p1 * FX(0.899976223); p2 = p5 - p2 * FX(2.562915447); p3 = -p3 * FX(1.961570560); p4 = -p4 * FX(0.390180644); \
    t3 += p1 + p4; t2 += p2 + p3; t1 += p2 + p4; t0 += p1 + p3;
static inline uint8_t clamp8(int v) { return (unsigned)v > 255 ? (v < 0 ? 0 : 255) : (uint8_t)v; }
static void j_idct(const int16_t *in, const uint16_t *q, uint8_t *out, int stride) {
    int32_t t[64], c[64];
    int ac = 0; for (int i = 0; i < 64; i++) { c[i] = in[i] * (int32_t)q[i]; if (c[i] > 2047) c[i] = 2047; if (c[i] < -2048) c[i] = -2048;    if (i) ac |= c[i]; }
    if (!ac) { uint8_t v = clamp8(((c[0] + 4) >> 3) + 128); for (int y = 0; y < 8; y++) memset(out + y * stride, v, 8); return; }
    for (int x = 0; x < 8; x++) {
        if (!(c[8 + x] | c[16 + x] | c[24 + x] | c[32 + x] | c[40 + x] | c[48 + x] | c[56 + x])) { int32_t v = c[x] * 4; for (int y = 0; y < 8; y++) t[y * 8 + x] = v; continue; }
        IDCT1(c[x], c[8 + x], c[16 + x], c[24 + x], c[32 + x], c[40 + x], c[48 + x], c[56 + x])
        x0 += 512; x1 += 512; x2 += 512; x3 += 512;
        t[x] = (x0 + t3) >> 10; t[56 + x] = (x0 - t3) >> 10; t[8 + x] = (x1 + t2) >> 10; t[48 + x] = (x1 - t2) >> 10;
        t[16 + x] = (x2 + t1) >> 10; t[40 + x] = (x2 - t1) >> 10; t[24 + x] = (x3 + t0) >> 10; t[32 + x] = (x3 - t0) >> 10;
    }
    for (int y = 0; y < 8; y++) {
        const int32_t *s = t + y * 8; uint8_t *o = out + y * stride;
        IDCT1(s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7])
        x0 += 65536 + (128 << 17); x1 += 65536 + (128 << 17); x2 += 65536 + (128 << 17); x3 += 65536 + (128 << 17);
        o[0] = clamp8((x0 + t3) >> 17); o[7] = clamp8((x0 - t3) >> 17); o[1] = clamp8((x1 + t2) >> 17); o[6] = clamp8((x1 - t2) >> 17);
        o[2] = clamp8((x2 + t1) >> 17); o[5] = clamp8((x2 - t1) >> 17); o[3] = clamp8((x3 + t0) >> 17); o[4] = clamp8((x3 - t0) >> 17);
    }
}
static void j_block(jd *d, jc *c, int X, int Y, const int16_t *co) {
    int k = d->k, s = 8 / k; uint8_t *o = c->pl + (size_t)Y * s * c->pw + X * s;
    if (k == 1) { j_idct(co, d->q[c->tq], o, c->pw); return; }
    if (k == 8) { int v = co[0] * (int)d->q[c->tq][0]; if (v > 2047) v = 2047; if (v < -2048) v = -2048; *o = clamp8(((v + 4) >> 3) + 128); return; }
    uint8_t t[64]; j_idct(co, d->q[c->tq], t, 8);
    for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) { int sum = k * k / 2; for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) sum += t[(y * k + j) * 8 + x * k + i]; o[y * c->pw + x] = (uint8_t)(sum / (k * k)); }
}
static int j_scan(jd *d, int *comps, int ns, int ss, int se, int ah, int al) {
    d->bc = 0; d->bb = 0; d->eobrun = 0; d->hit_marker = 0; for (int i = 0; i < d->nc; i++) d->c[i].dcpred = 0;
    int single = ns == 1; int mx, my; jc *c0 = &d->c[comps[0]];
    if (single) { mx = (d->w * c0->h + d->hmax * 8 - 1) / (d->hmax * 8); my = (d->h * c0->v + d->vmax * 8 - 1) / (d->vmax * 8); } else { mx = d->mcux; my = d->mcuy; }
    int cnt = 0;
    for (int r = 0; r < my; r++) for (int cc = 0; cc < mx; cc++) {
        if (d->ri && cnt && cnt % d->ri == 0) j_restart(d);
        cnt++;
        for (int si = 0; si < ns; si++) {
            jc *c = &d->c[comps[si]]; int bh = single ? 1 : c->v, bw = single ? 1 : c->h;
            for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
                int X = single ? cc : cc * c->h + bx, Y = single ? r : r * c->v + by; if (X >= c->bw || Y >= c->bh) continue;
                int16_t *blk = d->prog ? c->co + ((size_t)Y * c->bw + X) * 64 : c->co;
                if (!d->prog) memset(blk, 0, 64 * sizeof *blk);
                if (!d->prog) {
                    int t = j_huff(d, &d->dc[c->td]); if (t < 0 || t > 16) return 0; int df = t ? j_ext(j_bits(d, t), t) : 0; c->dcpred += df; blk[0] = (int16_t)c->dcpred;
                    for (int k = 1; k < 64;) { int rs = j_huff(d, &d->ac[c->ta]); if (rs < 0) return 0; int rr = rs >> 4, s = rs & 15; if (!s) { if (rr == 15) { k += 16; continue; } break; } k += rr; if (k > 63) break; blk[zz[k]] = (int16_t)j_ext(j_bits(d, s), s); k++; }
                    j_block(d, c, X, Y, blk);
                } else if (ss == 0) {
                    if (!ah) { int t = j_huff(d, &d->dc[c->td]); if (t < 0 || t > 16) return 0; int df = t ? j_ext(j_bits(d, t), t) : 0; c->dcpred += df; blk[0] = (int16_t)(c->dcpred * (1 << al)); }
                    else if (j_bit(d)) blk[0] |= (int16_t)(1 << al);
                } else if (!ah) {
                    if (d->eobrun > 0) { d->eobrun--; continue; }
                    for (int k = ss; k <= se;) { int rs = j_huff(d, &d->ac[c->ta]); if (rs < 0) return 0; int rr = rs >> 4, s = rs & 15;
                        if (!s) { if (rr < 15) { d->eobrun = (1 << rr) - 1; if (rr) d->eobrun += j_bits(d, rr); break; } k += 16; continue; }
                        k += rr; if (k > 63) break; blk[zz[k]] = (int16_t)(j_ext(j_bits(d, s), s) * (1 << al)); k++; }
                } else {
                    int p1 = 1 << al, m1 = -1 * (1 << al); int k = ss;
                    if (d->eobrun <= 0) {
                        for (; k <= se; k++) {
                            int rs = j_huff(d, &d->ac[c->ta]); if (rs < 0) return 0; int rr = rs >> 4, s = rs & 15, val = 0;
                            if (!s) { if (rr < 15) { d->eobrun = 1 << rr; if (rr) d->eobrun += j_bits(d, rr); break; } }
                            else val = j_bit(d) ? p1 : m1;
                            for (; k <= se; k++) { int16_t *cf = &blk[zz[k]]; if (*cf) { if (j_bit(d)) { if ((*cf & p1) == 0) *cf = (int16_t)(*cf >= 0 ? *cf + p1 : *cf + m1); } } else { if (rr == 0) break; rr--; } }
                            if (val && k <= se) blk[zz[k]] = (int16_t)val;
                        }
                    }
                    if (d->eobrun > 0) { for (; k <= se; k++) { int16_t *cf = &blk[zz[k]]; if (*cf && j_bit(d)) { if ((*cf & p1) == 0) *cf = (int16_t)(*cf >= 0 ? *cf + p1 : *cf + m1); } } d->eobrun--; }
                }
            }
        }
    }
    return 1;
}
static int jpeg_hdr(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h) {
    uint32_t p = 2; while (p + 4 <= n) { if (b[p] != 0xff) { p++; continue; } int m = b[p + 1]; if (m == 0xff) { p++; continue; } if (m == 0xd8 || (m >= 0xd0 && m <= 0xd7) || m == 1) { p += 2; continue; } uint32_t l = be16(b + p + 2);
        if ((m >= 0xc0 && m <= 0xcf) && m != 0xc4 && m != 0xc8 && m != 0xcc) { if (p + 9 > n) return 0; *h = be16(b + p + 5); *w = be16(b + p + 7); return *w && *h; } p += 2 + l; }
    return 0;
}
static int jpeg_decode(image *im, const uint8_t *b, uint32_t n, int k) {
    jd *d = calloc(1, sizeof *d); if (!d) return 0; d->k = k; d->s = b; d->n = n; int ok = 0; uint32_t p = 2; int have_sof = 0; uint8_t *out = 0;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 64; k++) d->q[i][k] = 1;
    while (p + 4 <= n) {
        if (b[p] != 0xff) { p++; continue; } int m = b[p + 1]; if (m == 0xff) { p++; continue; } if (m == 0xd8 || m == 1 || (m >= 0xd0 && m <= 0xd7)) { p += 2; continue; } if (m == 0xd9) break;
        uint32_t l = be16(b + p + 2); if (l < 2 || p + 2 + l > n) break; const uint8_t *s = b + p + 4; uint32_t sl = l - 2;
        if (m == 0xdb) { while (sl) { int pq = s[0] >> 4, tq = s[0] & 15; if (tq > 3) goto done; s++; sl--; if (sl < (uint32_t)(pq ? 128 : 64)) goto done; for (int i = 0; i < 64; i++) { d->q[tq][zz[i]] = pq ? (uint16_t)be16(s + 2 * i) : s[i]; } s += pq ? 128 : 64; sl -= pq ? 128 : 64; } }
        else if (m == 0xc4) { while (sl >= 17) { int tc = s[0] >> 4, th = s[0] & 15; if (th > 3) goto done; jh *h = tc ? &d->ac[th] : &d->dc[th]; int tot = 0; h->bits[0] = 0; for (int i = 1; i <= 16; i++) { h->bits[i] = s[i]; tot += s[i]; } if (tot > 256 || sl < 17 + (uint32_t)tot) goto done; memcpy(h->val, s + 17, (size_t)tot); jh_build(h); s += 17 + tot; sl -= 17 + (uint32_t)tot; } }
        else if (m == 0xc0 || m == 0xc1 || m == 0xc2) {
            if (have_sof || sl < 6 || s[0] != 8) goto done; d->prog = m == 0xc2; d->h = (int)be16(s + 1); d->w = (int)be16(s + 3); d->nc = s[5]; if (!d->w || !d->h || (d->nc != 1 && d->nc != 3 && d->nc != 4) || sl < 6 + 3u * d->nc || (uint64_t)d->w * d->h > MAX_PIXELS) goto done;
            for (int i = 0; i < d->nc; i++) { jc *c = &d->c[i]; c->id = s[6 + 3 * i]; c->h = s[7 + 3 * i] >> 4; c->v = s[7 + 3 * i] & 15; c->tq = s[8 + 3 * i] & 3; if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) goto done; if (c->h > d->hmax) d->hmax = c->h; if (c->v > d->vmax) d->vmax = c->v; }
            d->mcux = (d->w + 8 * d->hmax - 1) / (8 * d->hmax); d->mcuy = (d->h + 8 * d->vmax - 1) / (8 * d->vmax);
            for (int i = 0; i < d->nc; i++) { jc *c = &d->c[i]; c->bw = d->mcux * c->h; c->bh = d->mcuy * c->v; c->co = calloc(d->prog ? (size_t)c->bw * c->bh : 1, 64 * sizeof(int16_t)); c->pw = c->bw * (8 / d->k); c->pl = malloc((size_t)c->pw * (c->bh * (8 / d->k))); if (!c->co || !c->pl) goto done; memset(c->pl, 128, (size_t)c->pw * (c->bh * (8 / d->k))); }
            have_sof = 1;
        } else if (m == 0xc3 || (m >= 0xc5 && m <= 0xcf && m != 0xc8 && m != 0xcc)) goto done;
        else if (m == 0xdd) { if (sl >= 2) d->ri = (int)be16(s); }
        else if (m == 0xee && sl >= 12 && !memcmp(s, "Adobe", 5)) d->adobe = s[11] + 1;
        else if (m == 0xda) {
            if (!have_sof || sl < 1) goto done; int ns = s[0]; if (ns < 1 || ns > 4 || sl < 1 + 2u * ns + 3) goto done; int comps[4];
            for (int i = 0; i < ns; i++) { int id = s[1 + 2 * i], found = -1; for (int k = 0; k < d->nc; k++) if (d->c[k].id == id) found = k; if (found < 0) goto done; comps[i] = found; d->c[found].td = s[2 + 2 * i] >> 4 & 3; d->c[found].ta = s[2 + 2 * i] & 3; }
            int ss = s[1 + 2 * ns], se = s[2 + 2 * ns], ah = s[3 + 2 * ns] >> 4, al = s[3 + 2 * ns] & 15; if (!d->prog) { ss = 0; se = 63; ah = al = 0; } if (se > 63 || ss > se) goto done;
            d->pos = p + 2 + l;
            if (!j_scan(d, comps, ns, ss, se, ah, al)) {  }
            p = d->pos; while (p + 1 < n && !(b[p] == 0xff && b[p + 1] != 0 && !(b[p + 1] >= 0xd0 && b[p + 1] <= 0xd7) && b[p + 1] != 0xff)) p++; continue;
        }
        p += 2 + l;
    }
done:
    if (have_sof) {
        int W = (d->w + d->k - 1) / d->k, H = (d->h + d->k - 1) / d->k, complete = 1;
        for (int i = 0; i < d->nc; i++) if (!d->c[i].pl) complete = 0;
        out = complete ? malloc((size_t)W * H * 4) : 0; uint8_t *pl[4] = { 0 }; int pw[4] = { 0 };
        for (int i = 0; i < d->nc && out; i++) { jc *c = &d->c[i]; pl[i] = c->pl; pw[i] = c->pw;
            if (d->prog) for (int y = 0; y < c->bh; y++) for (int x = 0; x < c->bw; x++) j_block(d, c, x, y, c->co + ((size_t)y * c->bw + x) * 64); }
        uint8_t *rows = out ? malloc((size_t)W * 4) : 0; if (out && !rows) { free(out); out = 0; }
        if (out) {
            int adobe = d->adobe;
            for (int y = 0; y < H; y++) {
                const uint8_t *line[4];
                for (int i = 0; i < d->nc; i++) {
                    jc *c = &d->c[i]; int hs = d->hmax / c->h, vs = d->vmax / c->v; uint8_t *r = rows + (size_t)i * W;
                    const uint8_t *src = pl[i] + (size_t)(y * c->v / d->vmax) * pw[i];
                    if (hs == 1 && d->hmax % c->h == 0) line[i] = src;
                    else if (hs == 2 && vs <= 2 && d->hmax % c->h == 0) {
                        int cw = (W * c->h + d->hmax - 1) / d->hmax; const uint8_t *far = src; int vert = vs == 2;
                        if (vert) { int cy = y / 2, ny = (y & 1) ? cy + 1 : cy - 1, chh = (H * c->v + d->vmax - 1) / d->vmax; if (ny < 0) ny = 0; if (ny >= chh) ny = chh - 1; far = pl[i] + (size_t)ny * pw[i]; }
                        for (int x = 0; x < W; x++) {
                            int cx = x >> 1, nx = (x & 1) ? cx + 1 : cx - 1; if (nx < 0) nx = 0; if (nx >= cw) nx = cw - 1;
                            r[x] = vert ? (uint8_t)((3 * (3 * src[cx] + far[cx]) + 3 * src[nx] + far[nx] + ((x & 1) ? 7 : 8)) >> 4) : (uint8_t)((3 * src[cx] + src[nx] + ((x & 1) ? 1 : 2)) >> 2);
                        }
                        line[i] = r;
                    } else { for (int x = 0; x < W; x++) r[x] = src[x * c->h / d->hmax]; line[i] = r; }
                }
                uint8_t *o = out + (size_t)y * W * 4;
                if (d->nc == 1) for (int x = 0; x < W; x++, o += 4) { o[0] = o[1] = o[2] = line[0][x]; o[3] = 255; }
                else if (d->nc == 3 && adobe != 1) for (int x = 0; x < W; x++, o += 4) {
                    int Y = (line[0][x] << 16) + 32768, cb = line[1][x] - 128, cr = line[2][x] - 128;
                    o[0] = clamp8((Y + 91881 * cr) >> 16); o[1] = clamp8((Y - 22554 * cb - 46802 * cr) >> 16); o[2] = clamp8((Y + 116130 * cb) >> 16); o[3] = 255;
                }
                else if (d->nc == 3) for (int x = 0; x < W; x++, o += 4) { o[0] = line[0][x]; o[1] = line[1][x]; o[2] = line[2][x]; o[3] = 255; }
                else for (int x = 0; x < W; x++, o += 4) {
                    int c4[4] = { line[0][x], line[1][x], line[2][x], line[3][x] };
                    if (adobe == 3) { int Y = (c4[0] << 16) + 32768, cb = c4[1] - 128, cr = c4[2] - 128; c4[0] = clamp8((Y + 91881 * cr) >> 16); c4[1] = clamp8((Y - 22554 * cb - 46802 * cr) >> 16); c4[2] = clamp8((Y + 116130 * cb) >> 16); }
                    o[0] = (uint8_t)(c4[0] * c4[3] / 255); o[1] = (uint8_t)(c4[1] * c4[3] / 255); o[2] = (uint8_t)(c4[2] * c4[3] / 255); o[3] = 255;
                }
            }
            im->w = (uint32_t)W; im->h = (uint32_t)H; im->nframes = 1; im->px = out; ok = 1;
        }
        free(rows);
    }
    for (int i = 0; i < 4; i++) { free(d->c[i].co); free(d->c[i].pl); }
    free(d); return ok;
}

static uint32_t le32b(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int bmp_hdr(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h, int *topdown) {
    if (n < 26) return 0; uint32_t hs = le32b(b + 14); int32_t sw, sh;
    if (hs == 12) { sw = (int32_t)le16(b + 18); sh = (int32_t)le16(b + 20); }
    else { if (hs < 40 || n < 54) return 0; sw = (int32_t)le32b(b + 18); sh = (int32_t)le32b(b + 22); }
    if (sw <= 0 || sh == 0 || sh == INT32_MIN || sw > 16384 || sh > 16384 || sh < -16384) return 0;
    *w = (uint32_t)sw; *h = (uint32_t)(sh < 0 ? -sh : sh); if (topdown) *topdown = sh < 0; return (uint64_t)*w * *h <= (1u << 24);
}
static int bmp_channel(uint32_t v, uint32_t mask) { if (!mask) return 0; while (!(mask & 1)) { mask >>= 1; v >>= 1; } return (int)((uint64_t)(v & mask) * 255 / mask); }
static int bmp_decode(image *im, const uint8_t *b, uint32_t n) {
    uint32_t w, h; int top = 0; if (!bmp_hdr(b, n, &w, &h, &top)) return 0;
    uint32_t off = le32b(b + 10), hs = le32b(b + 14), bpp = hs == 12 ? le16(b + 24) : le16(b + 28), comp = hs == 12 ? 0 : le32b(b + 30);
    if ((bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) || (comp != 0 && !(comp == 3 && (bpp == 16 || bpp == 32)))) return 0;
    uint32_t stride = ((w * bpp + 31) / 32) * 4; if (off > n || (uint64_t)stride * h > n - off) return 0;
    uint32_t m[3] = { bpp == 16 ? 0x7c00u : 0xff0000u, bpp == 16 ? 0x3e0u : 0xff00u, bpp == 16 ? 0x1fu : 0xffu };
    if (comp == 3) { if (n < 66) return 0; for (int i = 0; i < 3; i++) m[i] = le32b(b + 54 + 4 * i); }
    uint32_t pal = 14 + hs, psz = hs == 12 ? 3 : 4, ncol = 0;
    if (bpp <= 8) { ncol = 1u << bpp; if (hs != 12 && le32b(b + 46) && le32b(b + 46) < ncol) ncol = le32b(b + 46); if (pal > n || (uint64_t)ncol * psz > n - pal) return 0; }
    uint8_t *out = malloc((size_t)w * h * 4); if (!out) return 0;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *s = b + off + (size_t)stride * (top ? y : h - 1 - y); uint8_t *o = out + (size_t)y * w * 4;
        for (uint32_t x = 0; x < w; x++, o += 4) {
            if (bpp <= 8) { uint32_t i = bpp == 8 ? s[x] : bpp == 4 ? (s[x / 2] >> (x & 1 ? 0 : 4)) & 15 : (s[x / 8] >> (7 - (x & 7))) & 1; if (i >= ncol) i = 0; const uint8_t *c = b + pal + i * psz; o[0] = c[2]; o[1] = c[1]; o[2] = c[0]; }
            else if (bpp == 24) { o[0] = s[3 * x + 2]; o[1] = s[3 * x + 1]; o[2] = s[3 * x]; }
            else { uint32_t v = bpp == 16 ? le16(s + 2 * x) : le32b(s + 4 * x); for (int k = 0; k < 3; k++) o[k] = (uint8_t)bmp_channel(v, m[k]); }
            o[3] = 255;
        }
    }
    im->w = w; im->h = h; im->nframes = 1; im->px = out; return 1;
}

int img_sniff(const uint8_t *b, uint32_t n) { int t = sniff_raster(b, n); return t ? t : svg_sniff(b, n) ? IMG_SVG : 0; }
int img_size(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h) {
    switch (img_sniff(b, n)) {
    case IMG_SVG: return svg_file_size(b, n, w, h);
    case IMG_PNG: return png_hdr(b, n, w, h);
    case IMG_GIF: if (n < 10) return 0; *w = le16(b + 6); *h = le16(b + 8); return *w && *h;
    case IMG_JPEG: return jpeg_hdr(b, n, w, h);
    case IMG_BMP: return bmp_hdr(b, n, w, h, 0);
    }
    return 0;
}
int img_decode(image *im, const uint8_t *b, uint32_t n) {
    memset(im, 0, sizeof *im);
    switch (img_sniff(b, n)) { case IMG_SVG: return svg_file_render(b, n, 0, 0, im); case IMG_PNG: return png_decode(im, b, n); case IMG_GIF: return gif_decode(im, b, n); case IMG_JPEG: return jpeg_decode(im, b, n, 1); case IMG_BMP: return bmp_decode(im, b, n); }
    return 0;
}
static int reduce(image *im, uint32_t k) {
    uint32_t w = (im->w + k - 1) / k, h = (im->h + k - 1) / k, nf = im->nframes ? im->nframes : 1;
    uint8_t *out = malloc((size_t)w * h * 4 * nf); if (!out) return 0;
    for (uint32_t f = 0; f < nf; f++) for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        uint32_t sum[4] = { 0 }, cnt = 0;
        for (uint32_t j = y * k; j < (y + 1) * k && j < im->h; j++) for (uint32_t i = x * k; i < (x + 1) * k && i < im->w; i++, cnt++) {
            const uint8_t *p = im->px + ((size_t)f * im->h + j) * im->w * 4 + i * 4; uint32_t a = p[3]; sum[0] += p[0] * a; sum[1] += p[1] * a; sum[2] += p[2] * a; sum[3] += a; }
        uint8_t *o = out + ((size_t)f * h + y) * w * 4 + x * 4;
        for (int c = 0; c < 3; c++) o[c] = sum[3] ? (uint8_t)(sum[c] / sum[3]) : 0;
        o[3] = (uint8_t)(cnt ? sum[3] / cnt : 0);
    }
    free(im->px); im->px = out; im->w = w; im->h = h; return 1;
}
int img_decode_max(image *im, const uint8_t *b, uint32_t n, uint32_t max_px) {
    uint32_t w, h, k = 1; if (!max_px || !img_size(b, n, &w, &h)) return img_decode(im, b, n);
    while (k < 8 && (uint64_t)((w + k - 1) / k) * ((h + k - 1) / k) > max_px) k *= 2;
    int type = img_sniff(b, n);
    if (k == 1 || type == IMG_SVG) return img_decode(im, b, n);
    if (type == IMG_JPEG) { memset(im, 0, sizeof *im); return jpeg_decode(im, b, n, (int)k); }
    if ((uint64_t)w * h / 16 > max_px) return 0;
    if (!img_decode(im, b, n)) return 0;
    if (!reduce(im, k)) { img_free(im); return 0; }
    return 1;
}
