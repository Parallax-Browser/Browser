#!/usr/bin/env python3
import sys
def cesc(s):
    out = []
    for b in s.encode("utf-8"):
        c = chr(b)
        if c in '"\\': out.append("\\" + c)
        elif 32 <= b < 127 and c != "?": out.append(c)
        else: out.append("\\%03o" % b)
    return "".join(out)
rows = []
for ln in open("tests/es3_cases.txt", encoding="utf-8"):
    ln = ln.rstrip("\n")
    if not ln or ln.startswith("#"): continue
    code, exp = ln.split("\t", 1) if "\t" in ln else (ln, "")
    rows.append((code.replace("§", "\n"), exp.replace("§", "\n")))
with open("tests/es3_cases.inc", "w") as f:
    for c, e in rows: f.write('{"%s","%s"},\n' % (cesc(c), cesc(e)))
sys.stderr.write("%d cases\n" % len(rows))
