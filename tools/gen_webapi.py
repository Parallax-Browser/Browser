out = []
for ln in open("web/webapi.js", encoding="utf-8"):
    s = ln.strip()
    if not s or s.startswith("//"):
        continue
    out.append(s)
src = "\n".join(out).encode("utf-8")
with open("web/webapi.inc", "w") as f:
    f.write("static const char webapi_js[] = {\n")
    for i in range(0, len(src), 20):
        f.write("".join("%d," % (b if b < 128 else b - 256) for b in src[i:i + 20]) + "\n")
    f.write("0 };\n")
