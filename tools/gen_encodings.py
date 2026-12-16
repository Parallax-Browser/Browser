import json, re, sys

src, out = sys.argv[1], sys.argv[2]
text = open(src, encoding="utf-8").read()
data = json.loads(text[text.index("["):text.rindex("]") + 1])
pairs = sorted((label, enc["name"]) for group in data for enc in group["encodings"] for label in enc["labels"])
with open(out, "w") as f:
    f.write("static const struct { const char *label, *name; } cs_names[] = {\n")
    for label, name in pairs:
        f.write('    { "%s", "%s" },\n' % (label, name))
    f.write("};\n")
