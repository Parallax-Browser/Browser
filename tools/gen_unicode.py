#!/usr/bin/env python3
import sys, unicodedata
GC = ["Cn","Lu","Ll","Lt","Lm","Lo","Mn","Mc","Me","Nd","Nl","No","Pc","Pd","Ps","Pe",
      "Pi","Pf","Po","Sm","Sc","Sk","So","Zs","Zl","Zp","Cc","Cf","Cs","Co"]
B = 128
def rec(cp):
    c = chr(cp)
    gc = GC.index(unicodedata.category(c))
    u = c.upper(); l = c.lower()
    du = ord(u) - cp if len(u) == 1 else 0
    dl = ord(l) - cp if len(l) == 1 else 0
    return (gc, du, dl)
recs, rid, blocks, bid, s1 = [], {}, [], {}, []
for base in range(0, 0x110000, B):
    blk = []
    for cp in range(base, base + B):
        r = rec(cp)
        if r not in rid: rid[r] = len(recs); recs.append(r)
        blk.append(rid[r])
    t = tuple(blk)
    if t not in bid: bid[t] = len(blocks); blocks.append(t)
    s1.append(bid[t])
assert len(recs) < 65536 and len(blocks) < 65536
def arr(name, ty, vals, per=16):
    print("static const %s %s[%d] = {" % (ty, name, len(vals)))
    for i in range(0, len(vals), per):
        print("  " + ",".join(str(v) for v in vals[i:i+per]) + ",")
    print("};")
print("#define UNI_BLOCK 128")
arr("uni_s1", "uint16_t", s1)
arr("uni_s2", "uint8_t" if len(recs) < 256 else "uint16_t", [v for b in blocks for v in b], 32)
arr("uni_gc", "uint8_t", [r[0] for r in recs], 32)
arr("uni_up", "int32_t", [r[1] for r in recs])
arr("uni_lo", "int32_t", [r[2] for r in recs])
h = 2166136261
for cp in range(0x110000):
    for x in rec(cp):
        h = ((h ^ (x & 0xFFFFFFFF)) * 16777619) & 0xFFFFFFFF
print("#define UNI_CHECKSUM %du" % h)
sys.stderr.write("recs=%d blocks=%d\n" % (len(recs), len(blocks)))
