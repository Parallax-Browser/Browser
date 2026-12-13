#!/usr/bin/env python3
import os, re, sys, unicodedata
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
def lines(name):
    for l in open(os.path.join(root, "specs/ucd", name), encoding="utf-8"):
        l = l.split("#")[0].strip()
        if l:
            yield [x.strip() for x in l.split(";")]
def span(s):
    a, _, b = s.partition("..")
    return int(a, 16), int(b or a, 16)
def props(name):
    r = {}
    for f in lines(name):
        if len(f) == 2:
            r.setdefault(f[1], []).append(span(f[0]))
    return r
def merge(ranges):
    out = []
    for a, b in sorted(ranges):
        if out and a <= out[-1][1] + 1:
            out[-1][1] = max(out[-1][1], b)
        else:
            out.append([a, b])
    return out

BINARY = """ASCII_Hex_Digit:AHex Alphabetic:Alpha Bidi_Control:Bidi_C Bidi_Mirrored:Bidi_M Case_Ignorable:CI Cased
Changes_When_Casefolded:CWCF Changes_When_Casemapped:CWCM Changes_When_Lowercased:CWL Changes_When_NFKC_Casefolded:CWKCF
Changes_When_Titlecased:CWT Changes_When_Uppercased:CWU Dash Default_Ignorable_Code_Point:DI Deprecated:Dep Diacritic:Dia
Emoji Emoji_Component:EComp Emoji_Modifier:EMod Emoji_Modifier_Base:EBase Emoji_Presentation:EPres Extended_Pictographic:ExtPict
Extender:Ext Grapheme_Base:Gr_Base Grapheme_Extend:Gr_Ext Hex_Digit:Hex IDS_Binary_Operator:IDSB IDS_Trinary_Operator:IDST
ID_Continue:IDC ID_Start:IDS Ideographic:Ideo Join_Control:Join_C Logical_Order_Exception:LOE Lowercase:Lower Math
Noncharacter_Code_Point:NChar Pattern_Syntax:Pat_Syn Pattern_White_Space:Pat_WS Quotation_Mark:QMark Radical
Regional_Indicator:RI Sentence_Terminal:STerm Soft_Dotted:SD Terminal_Punctuation:Term Unified_Ideograph:UIdeo
Uppercase:Upper Variation_Selector:VS White_Space:space XID_Continue:XIDC XID_Start:XIDS""".split()
data = {}
for f in ("PropList.txt", "DerivedCoreProperties.txt", "emoji-data.txt", "DerivedBinaryProperties.txt", "DerivedNormalizationProps.txt"):
    for k, v in props(f).items():
        data.setdefault(k, []).extend(v)

alias = {}
for f in lines("PropertyValueAliases.txt"):
    if f[0] == "sc":
        alias[f[2]] = [f[1], f[2]] + f[3:]
sc = props("Scripts.txt")
assigned = merge([r for v in sc.values() for r in v])
unknown, at = [], 0
for a, b in assigned:
    if a > at:
        unknown.append((at, a - 1))
    at = b + 1
unknown.append((at, 0x10FFFF))
sc["Unknown"] = unknown
ext = []
for f in lines("ScriptExtensions.txt"):
    ext.append((span(f[0]), f[1].split()))
def scx(long):
    cps = set()
    for a, b in sc.get(long, []):
        cps.update(range(a, b + 1))
    for (a, b), names in ext:
        cps.difference_update(range(a, b + 1))
    for (a, b), names in ext:
        if set(names) & set(alias[long]):
            cps.update(range(a, b + 1))
    return merge([(c, c) for c in cps])

pool, seen, entries = [], {}, []
def table(ranges):
    key = tuple(map(tuple, merge(ranges)))
    if key not in seen:
        seen[key] = (len(pool), len(key))
        at = 0
        for a, b in key:
            for v in (a - at, b - a):
                while v >= 0x80:
                    pool.append(v & 0x7F | 0x80)
                    v >>= 7
                pool.append(v)
            at = b
    return seen[key]
for item in BINARY:
    long, _, short = item.partition(":")
    if long == "Bidi_Mirrored":
        r = [(c, c) for c in range(0x110000) if unicodedata.mirrored(chr(c))]
    else:
        r = data[long]
    for n in filter(None, (long, short)):
        entries.append((n, "UP_BINARY") + table(r))
for n, r in (("ASCII", [(0, 0x7F)]), ("Any", [(0, 0x10FFFF)])):
    entries.append((n, "UP_BINARY") + table(r))
for long, names in alias.items():
    if long not in sc and not any(set(e[1]) & set(names) for e in ext):
        continue
    a, b = table(sc.get(long, [])), table(scx(long))
    for n in dict.fromkeys(names):
        entries.append((n, "UP_SCRIPT") + a)
        entries.append((n, "UP_SCRIPTX") + b)
entries.sort()

excl = set()
for f in lines("DerivedNormalizationProps.txt"):
    if len(f) > 1 and f[1] == "Full_Composition_Exclusion":
        a, b = span(f[0])
        excl.update(range(a, b + 1))
dpool, dec, comp, ccc = [], [], [], []
for c in range(0x110000):
    ch = chr(c)
    if unicodedata.combining(ch):
        if ccc and ccc[-1][1] == c - 1 and ccc[-1][2] == unicodedata.combining(ch):
            ccc[-1][1] = c
        else:
            ccc.append([c, c, unicodedata.combining(ch)])
    d = unicodedata.decomposition(ch)
    if not d or 0xAC00 <= c <= 0xD7A3:
        continue
    compat = d[0] == "<"
    cps = [int(x, 16) for x in d.split() if x[0] != "<"]
    dec.append((c, len(dpool), len(cps), int(compat)))
    dpool.extend(cps)
    if not compat and len(cps) == 2 and c not in excl:
        comp.append((cps[0], cps[1], c))
comp.sort()

def emit(out, decl, rows, per):
    out.write("static const %s[%d] = {\n" % (decl, len(rows)))
    for i in range(0, len(rows), per):
        out.write("  " + ",".join(rows[i:i + per]) + ",\n")
    out.write("};\n")
with open(os.path.join(root, "core/ucd.inc"), "w") as out:
    emit(out, "uint8_t up_pool", [str(b) for b in pool], 24)
    emit(out, "struct { const char *name; uint8_t kind; uint32_t at; uint16_t n; } up_names", ['{"%s",%s,%d,%d}' % e for e in entries], 4)
    emit(out, "uint32_t un_pool", [str(c) for c in dpool], 12)
    emit(out, "struct { uint32_t cp; uint16_t at; uint8_t n, compat; } un_dec", ["{%d,%d,%d,%d}" % d for d in dec], 6)
    emit(out, "struct { uint32_t a, b, c; } un_comp", ["{%d,%d,%d}" % c for c in comp], 6)
    emit(out, "struct { uint32_t lo, hi; uint8_t ccc; } un_ccc", ["{%d,%d,%d}" % tuple(x) for x in ccc], 6)
print("pool bytes", len(pool), "pool", len(dpool), "names", len(entries), "dec", len(dec), "comp", len(comp), "ccc", len(ccc), file=sys.stderr)
