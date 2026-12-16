import json, re, sys

encodings_js, indexes_js, out = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(encodings_js, encoding="utf-8").read()
groups = json.loads(text[text.index("["):text.rindex("]") + 1])
single = [g for g in groups if g["heading"] == "Legacy single-byte encodings"][0]["encodings"]
text = open(indexes_js, encoding="utf-8").read()
indexes = {m.group(1): json.loads(m.group(2)) for m in re.finditer(r'"([A-Za-z0-9_-]+)":(\[[^\]]*\])', text)}

def cname(name):
    return "cs_t_" + re.sub(r"[^a-z0-9]", "_", name.lower())

with open(out, "w") as f:
    for enc in single:
        index = indexes.get(enc["name"]) or indexes[enc["name"].replace("-I", "")]
        values = ",".join("0x%04x" % (0xFFFD if v is None else v) for v in index)
        f.write("static const uint16_t %s[128] = {%s};\n" % (cname(enc["name"]), values))
    f.write("static const struct { const char *label; const uint16_t *tab; } cs_labels[] = {\n")
    for enc in single:
        for label in enc["labels"]:
            f.write(' {"%s", %s},\n' % (label, cname(enc["name"])))
    f.write("};\n")
