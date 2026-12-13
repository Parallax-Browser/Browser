#!/usr/bin/env python3
import json, os, re, subprocess, sys

IDL = "specs/webref/idl/package"
SPECS = ("html dom cssom cssom-view fetch url xhr uievents storage encoding FileAPI selection-api clipboard-apis fullscreen "
         "websockets resize-observer intersection-observer hr-time user-timing webcrypto css-font-loading streams web-animations").split()

SAMPLES = {
    "Window": "window", "Document": "document", "Element": "document.body", "HTMLElement": "document.body", "Node": "document.body",
    "Text": "document.createTextNode('x')", "Comment": "document.createComment('x')", "DocumentFragment": "document.createDocumentFragment()",
    "Attr": "document.createAttribute('a')", "Range": "document.createRange()", "Selection": "getSelection()", "Event": "new Event('x')",
    "CustomEvent": "new CustomEvent('x')", "UIEvent": "new UIEvent('x')", "MouseEvent": "new MouseEvent('x')", "KeyboardEvent": "new KeyboardEvent('x')",
    "FocusEvent": "new FocusEvent('x')", "InputEvent": "new InputEvent('x')", "WheelEvent": "new WheelEvent('x')", "URL": "new URL('http://a/')",
    "URLSearchParams": "new URLSearchParams()", "Headers": "new Headers()", "Request": "new Request('http://a/')", "Response": "new Response('')",
    "XMLHttpRequest": "new XMLHttpRequest()", "FormData": "new FormData()", "Blob": "new Blob([])", "File": "new File([],'f')", "FileReader": "new FileReader()",
    "History": "history", "Location": "location", "Navigator": "navigator", "Storage": "localStorage", "Screen": "screen", "Performance": "performance",
    "DOMParser": "new DOMParser()", "XMLSerializer": "new XMLSerializer()", "TextEncoder": "new TextEncoder()", "TextDecoder": "new TextDecoder()",
    "AbortController": "new AbortController()", "MutationObserver": "new MutationObserver(function(){})", "IntersectionObserver": "new IntersectionObserver(function(){})",
    "ResizeObserver": "new ResizeObserver(function(){})", "CSSStyleDeclaration": "document.body.style", "DOMTokenList": "document.body.classList",
    "CanvasRenderingContext2D": "document.createElement('canvas').getContext('2d')", "NodeList": "document.childNodes", "HTMLCollection": "document.body.children",
    "DOMImplementation": "document.implementation", "TreeWalker": "document.createTreeWalker(document)", "NodeIterator": "document.createNodeIterator(document)",
    "StyleSheet": "document.styleSheets[0]", "CSSStyleSheet": "document.styleSheets[0]", "MediaQueryList": "matchMedia('(min-width:1px)')",
    "Crypto": "crypto", "SubtleCrypto": "crypto.subtle", "Clipboard": "navigator.clipboard", "FontFaceSet": "document.fonts", "WebSocket": "new WebSocket('ws://127.0.0.1:1/')",
    "ReadableStream": "new ReadableStream()", "Worker": "new Worker('data:,')", "MessageChannel": "new MessageChannel()", "DataTransfer": "new DataTransfer()",
    "CustomElementRegistry": "customElements", "ShadowRoot": "document.createElement('div').attachShadow({mode:'open'})", "ImageData": "new ImageData(1,1)",
    "Path2D": "new Path2D()", "Image": "new Image()",
}

def statements(text):
    text = re.sub(r"//[^\n]*|/\*.*?\*/", " ", text, flags=re.S)
    for m in re.finditer(r"(?:partial\s+)?interface\s+(mixin\s+)?(\w+)\s*(?::\s*\w+\s*)?\{(.*?)\n\};", text, flags=re.S):
        yield ("mixin" if m.group(1) else "interface"), m.group(2), m.group(3)
    for m in re.finditer(r"^(\w+)\s+includes\s+(\w+);", text, flags=re.M):
        yield "includes", m.group(1), m.group(2)

def members(body):
    out = set()
    body = re.sub(r"\[[^\]\[]*(?:\[[^\]]*\])?[^\]\[]*\]", " ", body)
    for st in body.split(";"):
        st = " ".join(st.split())
        if not st or st.startswith(("constructor", "const ", "iterable", "maplike", "setlike", "getter", "setter", "deleter", "legacycaller", "stringifier")) and "(" not in st.split(" ", 1)[0]:
            if not re.match(r"(getter|setter|deleter|stringifier) \S+.*?\b[a-z]\w*\s*\(", st):
                continue
        if st.startswith("static ") or st.startswith("const "):
            continue
        m = re.search(r"attribute\s+.*?\b(\w+)$", st) or re.search(r"\b(\w+)\s*\(", st)
        if m and m.group(1) not in ("constructor", "getter", "setter", "deleter"):
            out.add(m.group(1))
    return out

def main():
    ifaces, mixins, includes, origin = {}, {}, [], {}
    for spec in SPECS:
        p = os.path.join(IDL, spec + ".idl")
        if not os.path.exists(p):
            continue
        for kind, a, b in statements(open(p, encoding="utf-8").read()):
            if kind == "includes":
                includes.append((a, b))
            else:
                (mixins if kind == "mixin" else ifaces).setdefault(a, set()).update(members(b))
                origin.setdefault(a, spec)
    for a, b in includes:
        if a in ifaces:
            ifaces[a].update(mixins.get(b, set()))
    elements = json.load(open("specs/webref/elements/package/html.json"))
    elements = elements.get("elements", elements)
    for e in elements:
        if not e.get("obsolete") and e.get("interface", "").startswith("HTML") and e["interface"] != "HTMLElement":
            SAMPLES.setdefault(e["interface"], "document.createElement('%s')" % e["name"])
    css = json.load(open("specs/webref/css/package/css.json"))
    props = sorted({p["name"] for p in css["properties"] if not p["name"].startswith("-") and not p.get("legacyAliasOf")})

    probe = {i: [SAMPLES.get(i), sorted(m)] for i, m in ifaces.items()}
    js = """var P=%s,CP=%s,r={noiface:[],nosample:[],miss:{},have:0,all:0,css:[]};
for(var i in P){var s=P[i][0],m=P[i][1],o=null;if(!(i in window))r.noiface.push(i);
 if(s){try{o=eval(s)}catch(e){}}if(!o){r.nosample.push(i);continue}
 for(var k=0;k<m.length;k++){r.all++;var has=false;try{has=m[k] in o}catch(e){}if(has)r.have++;else(r.miss[i]=r.miss[i]||[]).push(m[k])}}
for(var i=0;i<CP.length;i++)if(CSS.supports(CP[i],"inherit"))r.css.push(CP[i]);
window.__r=JSON.stringify(r)""" % (json.dumps(probe), json.dumps(props))
    os.makedirs("build", exist_ok=True)
    open("build/audit.html", "w").write("<!DOCTYPE html><style>p{}</style><body><p>x</p><script>" + js + "</script>")
    open("build/audit.txt", "w").write("idle\nwait 1500\n" + "".join("js window.__r.slice(%d,%d)\n" % (i * 3000, i * 3000 + 3000) for i in range(30)) + "quit\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy")
    out = subprocess.run(["./build/browser", "--auto", "build/audit.txt", "build/audit.html"], capture_output=True, env=env, timeout=60)
    text = out.stdout.decode(errors="replace")
    joined = "".join(l[4:] for l in text.splitlines() if l.startswith("js: "))
    if not joined.startswith("{"):
        print(text[-2000:] + out.stderr.decode(errors="replace")[-2000:]); sys.exit(1)
    r = json.loads(joined)
    known = set(r["css"])
    print("interfaces missing as a global: %d of %d" % (len(r["noiface"]), len(ifaces)))
    print("members: %d of %d present on the sample objects (%d interfaces without a sample)" % (r["have"], r["all"], len(r["nosample"])))
    print("CSS properties recognised: %d of %d" % (len(known), len(props)))
    if "--all" in sys.argv:
        print("NOIFACE", " ".join(sorted(r["noiface"])))
        print("NOSAMPLE", " ".join(sorted(r["nosample"])))
        for i, m in sorted(r["miss"].items(), key=lambda x: -len(x[1])):
            print(i, ":", " ".join(m))
        print("CSS MISSING", " ".join(p for p in props if p not in known))

if __name__ == "__main__":
    main()
