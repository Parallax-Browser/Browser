import sys
src_path, out_path, name = (sys.argv[1:4] if len(sys.argv) > 3 else ("web/webapi.js", "web/webapi.inc", "webapi_js"))
out = []
for ln in open(src_path, encoding="utf-8"):
    s = ln.strip()
    if not s or s.startswith("//"):
        continue
    out.append(s)
src = "\n".join(out).encode("utf-8")
with open(out_path, "w") as f:
    f.write("static const char %s[] = {\n" % name)
    for i in range(0, len(src), 20):
        f.write("".join("%d," % (b if b < 128 else b - 256) for b in src[i:i + 20]) + "\n")
    f.write("0 };\n")
