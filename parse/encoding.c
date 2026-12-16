#include "encoding.h"
#include <ctype.h>
#include <string.h>

static const uint16_t cp1252[32] = {
    0x20ac,0x0081,0x201a,0x0192,0x201e,0x2026,0x2020,0x2021,
    0x02c6,0x2030,0x0160,0x2039,0x0152,0x008d,0x017d,0x008f,
    0x0090,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
    0x02dc,0x2122,0x0161,0x203a,0x0153,0x009d,0x017e,0x0178
};

enc_label enc_sniff(const uint8_t *b, uint32_t len) {
    if (len >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) return ENC_UTF8;
    if (len >= 2 && b[0] == 0xff && b[1] == 0xfe) return ENC_UTF16LE;
    if (len >= 2 && b[0] == 0xfe && b[1] == 0xff) return ENC_UTF16BE;
    return ENC_UTF8;
}
enc_label enc_from_name(const char *name) {
    if (!name) return ENC_UTF8;
    char n[32]; uint32_t i = 0;
    for (uint32_t j = 0; name[j] && i + 1 < sizeof n; j++) {
        char c = (char)tolower((unsigned char)name[j]);
        if (c != '-' && c != '_' && c != ' ') n[i++] = c;
    }
    n[i] = 0;
    if (!strcmp(n, "utf16") || !strcmp(n, "utf16le")) return ENC_UTF16LE;
    if (!strcmp(n, "utf16be")) return ENC_UTF16BE;
    if (!strcmp(n, "windows1252") || !strcmp(n, "cp1252")) return ENC_WINDOWS1252;
    if (!strcmp(n, "iso88591") || !strcmp(n, "latin1")) return ENC_ISO88591;
    return ENC_UTF8;
}

static int append_utf8(strbuf *out, uint32_t cp) {
    if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    uint8_t b[4]; uint32_t n;
    if (cp <= 0x7f) { b[0] = (uint8_t)cp; n = 1; }
    else if (cp <= 0x7ff) { b[0] = 0xc0 | (uint8_t)(cp >> 6); b[1] = 0x80 | (uint8_t)(cp & 63); n = 2; }
    else if (cp <= 0xffff) { b[0] = 0xe0 | (uint8_t)(cp >> 12); b[1] = 0x80 | (uint8_t)((cp >> 6) & 63); b[2] = 0x80 | (uint8_t)(cp & 63); n = 3; }
    else { b[0] = 0xf0 | (uint8_t)(cp >> 18); b[1] = 0x80 | (uint8_t)((cp >> 12) & 63); b[2] = 0x80 | (uint8_t)((cp >> 6) & 63); b[3] = 0x80 | (uint8_t)(cp & 63); n = 4; }
    return strbuf_append(out, b, n);
}

int enc_utf8_decode(const uint8_t *b, uint32_t len, strbuf *out) {
    if (!b || !out) return 0;
    uint32_t i = 0;
    if (len >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) i = 3;
    strbuf_reserve(out, len - i);
    uint32_t run = i;
    while (i < len) {
        uint32_t cp, n, min;
        uint8_t c = b[i];
        if (c < 0x80) { i++; continue; }
        if (c >= 0xc2 && c <= 0xdf) { cp = c & 0x1f; n = 2; min = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { cp = c & 0x0f; n = 3; min = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { cp = c & 0x07; n = 4; min = 0x10000; }
        else n = 0;
        int valid = n && (uint64_t)i + n <= len;
        for (uint32_t k = 1; valid && k < n; k++) {
            if ((b[i + k] & 0xc0) != 0x80) valid = 0;
            cp = (cp << 6) | (b[i + k] & 0x3f);
        }
        if (valid && cp >= min && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff)) { i += n; continue; }
        if (i > run) strbuf_append(out, b + run, i - run);
        append_utf8(out, 0xfffd); i++; run = i;
    }
    if (len > run) strbuf_append(out, b + run, len - run);
    return 1;
}

int enc_utf8_encode(const char *s, uint32_t len, strbuf *bytes) {
    if (!s || !bytes) return 0;
    return enc_utf8_decode((const uint8_t *)s, len, bytes);
}

static int decode_utf16(const uint8_t *b, uint32_t len, int big, strbuf *out) {
    uint32_t i = 0;
    if (len >= 2) {
        if (!big && b[0] == 0xff && b[1] == 0xfe) i = 2;
        if (big && b[0] == 0xfe && b[1] == 0xff) i = 2;
    }
    while (i + 1 < len) {
        uint16_t u = big ? (uint16_t)((uint16_t)b[i] << 8 | b[i + 1])
                          : (uint16_t)(b[i] | (uint16_t)b[i + 1] << 8);
        i += 2;
        if (u >= 0xd800 && u <= 0xdbff) {
            if (i + 1 < len) {
                uint16_t v = big ? (uint16_t)((uint16_t)b[i] << 8 | b[i + 1])
                                 : (uint16_t)(b[i] | (uint16_t)b[i + 1] << 8);
                if (v >= 0xdc00 && v <= 0xdfff) {
                    append_utf8(out, 0x10000u + (((uint32_t)u - 0xd800u) << 10) + (uint32_t)v - 0xdc00u);
                    i += 2; continue;
                }
            }
            append_utf8(out, 0xfffd);
        } else if (u >= 0xdc00 && u <= 0xdfff) {
            append_utf8(out, 0xfffd);
        } else {
            append_utf8(out, u);
        }
    }
    if (i < len) append_utf8(out, 0xfffd);
    return 1;
}

int enc_decode(const uint8_t *bytes, uint32_t len, enc_label label, strbuf *out) {
    if (!bytes || !out) return 0;
    if (label == ENC_UTF16LE) return decode_utf16(bytes, len, 0, out);
    if (label == ENC_UTF16BE) return decode_utf16(bytes, len, 1, out);
    if (label == ENC_WINDOWS1252 || label == ENC_ISO88591) {
        for (uint32_t i = 0; i < len; i++) {
            uint32_t cp = bytes[i];
            if (label == ENC_WINDOWS1252 && cp >= 0x80 && cp <= 0x9f) {
                cp = cp1252[cp - 0x80];
                if (cp >= 0x0081 && cp <= 0x008d && cp != 0x0081 && cp != 0x008d) cp = 0xfffd;
            }
            if (!append_utf8(out, cp)) return 0;
        }
        return 1;
    }
    return enc_utf8_decode(bytes, len, out);
}

int enc_encode(strbuf *utf8, enc_label label, strbuf *bytes) {
    if (!utf8 || !bytes) return 0;
    if (label == ENC_UTF8) return strbuf_append(bytes, strbuf_cstr(utf8), utf8->len);
    if (label == ENC_UTF16LE || label == ENC_UTF16BE) {
        uint32_t i = 0; const uint8_t *b = utf8->data;
        if (label == ENC_UTF16LE) strbuf_append(bytes, "\xff\xfe", 2);
        else strbuf_append(bytes, "\xfe\xff", 2);
        while (i < utf8->len) {
            uint32_t cp = b[i++];
            if (cp >= 0xc2 && cp < 0xe0 && i < utf8->len) {
                cp = ((cp & 0x1f) << 6) | (b[i++] & 0x3f);
            } else if (cp >= 0xe0 && cp < 0xf0 && i + 1 < utf8->len) {
                uint32_t a = b[i++] & 63, c = b[i++] & 63;
                cp = ((cp & 0xf) << 12) | (a << 6) | c;
            } else if (cp >= 0xf0 && i + 2 < utf8->len) {
                uint32_t a = b[i++] & 63, c = b[i++] & 63, d = b[i++] & 63;
                cp = ((cp & 7) << 18) | (a << 12) | (c << 6) | d;
            }
            uint16_t units[2]; uint32_t n = 0;
            if (cp > 0xffff) { cp -= 0x10000; units[n++] = 0xd800 | (uint16_t)(cp >> 10); units[n++] = 0xdc00 | (uint16_t)(cp & 1023); }
            else units[n++] = (uint16_t)cp;
            for (uint32_t k = 0; k < n; k++) {
                uint8_t x[2] = { label == ENC_UTF16LE ? (uint8_t)units[k] : (uint8_t)(units[k] >> 8),
                                 label == ENC_UTF16LE ? (uint8_t)(units[k] >> 8) : (uint8_t)units[k] };
                strbuf_append(bytes, x, 2);
            }
        }
        return 1;
    }
    uint32_t i = 0;
    const uint8_t *b = utf8->data;
    while (i < utf8->len) {
        uint32_t cp = b[i++];
        if (cp >= 0xc2 && cp < 0xe0 && i < utf8->len) {
            cp = ((cp & 0x1f) << 6) | (b[i++] & 0x3f);
        } else if (cp >= 0xe0 && cp < 0xf0 && i + 1 < utf8->len) {
            uint32_t a = b[i++] & 63, c = b[i++] & 63;
            cp = ((cp & 0xf) << 12) | (a << 6) | c;
        } else if (cp >= 0xf0 && i + 2 < utf8->len) {
            uint32_t a = b[i++] & 63, c = b[i++] & 63, d = b[i++] & 63;
            cp = ((cp & 7) << 18) | (a << 12) | (c << 6) | d;
        }
        uint8_t x = 0;
        if (label == ENC_ISO88591 && cp <= 0xff) x = (uint8_t)cp;
        else if (label == ENC_WINDOWS1252) {
            if (cp <= 0xff) x = (uint8_t)cp;
            else {
                for (uint32_t k = 0; k < 32; k++) if (cp1252[k] == cp) { x = (uint8_t)(0x80 + k); break; }
            }
        }
        if (!strbuf_append(bytes, &x, 1)) return 0;
    }
    return 1;
}
