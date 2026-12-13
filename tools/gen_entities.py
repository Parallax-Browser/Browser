#!/usr/bin/env python3
import html.entities as E, sys
BLK = 8
if len(sys.argv) > 1 and sys.argv[1] == "tests":
    for n in sorted(E.html5):
        if n.endswith(";"):
            esc = "".join("\\x%02x" % b for b in E.html5[n].encode())
            print('{"%s","%s"},' % (n[:-1], esc))
    sys.exit(0)
names = sorted(E.html5)
blob, offs, prev = bytearray(), [], ""
for i, n in enumerate(names):
    if i % BLK == 0: offs.append(len(blob)); prev = ""
    sh = 0
    while sh < min(len(n), len(prev)) and n[sh] == prev[sh]: sh += 1
    suf = n[sh:].encode(); v = [ord(c) for c in E.html5[n]]
    assert len(v) in (1, 2) and v[0] < 1 << 24 and (len(v) == 1 or v[1] < 1 << 16) and len(suf) < 64
    blob += bytes([sh, len(suf) | (0x80 if len(v) == 2 else 0)]) + suf + v[0].to_bytes(3, "little")
    if len(v) == 2: blob += v[1].to_bytes(2, "little")
    prev = n
assert len(blob) < 65536
def arr(name, ty, vals, per):
    print("static const %s %s[%d] = {" % (ty, name, len(vals)))
    for i in range(0, len(vals), per): print("  " + ",".join(map(str, vals[i:i+per])) + ",")
    print("};")
print("#define ENT_COUNT %d\n#define ENT_BLOCK %d" % (len(names), BLK))
arr("ent_blk", "uint16_t", offs, 16)
arr("ent_blob", "uint8_t", list(blob), 32)
sys.stderr.write("entries=%d blob=%d blocks=%d\n" % (len(names), len(blob), len(offs)))
