#!/usr/bin/env python3
import http.server, os, sys, urllib.parse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wpt_handlers
wpt_handlers.install()

REPORT = b"""setup({output: false});
add_completion_callback(function (tests, status) {
  var p = 0, f = [];
  for (var i = 0; i < tests.length; i++) { if (tests[i].status === 0) p++; else if (f.length < 4) f.push(tests[i].name + ": " + tests[i].message); }
  window.__tests = tests;
  window.__wpt = [status.status, p, tests.length, (f.join(" | ") + " " + (status.message || "")).replace(/\\s+/g, " ").slice(0, 400)].join("\\t");
});
"""

VENDOR = b"""(function () {
  var KEYS = {"\\uE000": null, "\\uE003": "Backspace", "\\uE004": "Tab", "\\uE006": "Enter", "\\uE007": "Enter", "\\uE00C": "Escape", "\\uE00D": " ", "\\uE012": "ArrowLeft", "\\uE013": "ArrowUp", "\\uE014": "ArrowRight", "\\uE015": "ArrowDown", "\\uE017": "Delete", "\\uE008": "Shift"};
  function center(el) { var r = el.getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; }
  function fire(t, type, x, y, button, buttons, pointer) {
    var Ctor = pointer && window.PointerEvent ? PointerEvent : MouseEvent;
    var e = new Ctor(type, {bubbles: true, cancelable: true, composed: true, clientX: x, clientY: y, screenX: x, screenY: y, button: button, buttons: buttons, view: window, pointerId: 1, pointerType: "mouse", isPrimary: true});
    Object.defineProperty(e, "isTrusted", {value: true});
    return t.dispatchEvent(e);
  }
  function key(t, k, down) {
    var e = new KeyboardEvent(down ? "keydown" : "keyup", {bubbles: true, cancelable: true, key: k, code: k.length === 1 ? (/[a-z]/i.test(k) ? "Key" + k.toUpperCase() : k) : k});
    var ok = t.dispatchEvent(e);
    if (down && ok && (k === "Enter" || k === " ") && t.localName !== "textarea" && (t.click)) { if (t.localName === "button" || t.localName === "a" || t.localName === "summary" || (t.localName === "input" && /^(button|submit|reset|checkbox|radio|image)$/.test(t.type))) { if (k === "Enter" || t.type !== "") t.click(); } }
    if (down && ok && k.length === 1 && "value" in t && !t.readOnly && !/^(button|submit|reset|checkbox|radio|image|file|color|range)$/.test(t.type || "")) { t.value += k; t.dispatchEvent(new Event("input", {bubbles: true})); }
    if (down && ok && k === "Tab" && document.activeElement) { var f = Array.prototype.filter.call(document.querySelectorAll("a[href],button,input,select,textarea,[tabindex]"), function (x) { return !x.disabled && x.tabIndex >= 0; }); var i = f.indexOf(document.activeElement); var n = f[(i + 1) % f.length]; if (n) n.focus(); }
    if (down && ok && k === "Escape") { }
    return ok;
  }
  var tdi = window.test_driver_internal;
  tdi.click = function (el) { var c = center(el), t = document.elementFromPoint(c[0], c[1]) || el; fire(t, "pointerdown", c[0], c[1], 0, 1, true); fire(t, "mousedown", c[0], c[1], 0, 1); if (t.focus) t.focus(); fire(t, "pointerup", c[0], c[1], 0, 0, true); fire(t, "mouseup", c[0], c[1], 0, 0); t.click(); return Promise.resolve(); };
  tdi.send_keys = function (el, keys) { if (el && el.focus) el.focus(); var t = document.activeElement || el || document.body; for (var ch of String(keys)) { var k = ch in KEYS ? KEYS[ch] : ch; if (k === null) continue; t = document.activeElement || t; key(t, k, true); key(t, k, false); } return Promise.resolve(); };
  tdi.action_sequence = function (seq) {
    if (seq.some(function (x) { return x.type === "wheel" || (x.type === "pointer" && x.parameters && x.parameters.pointerType && x.parameters.pointerType !== "mouse"); })) return Promise.reject(new Error("action_sequence() is not implemented by testdriver-vendor.js"));
    return new Promise(function (resolve) {
      var srcs = seq.map(function (s) { return {s: s, i: 0, x: 0, y: 0, down: 0, target: null}; }), step = 0, any = true;
      function run() {
        any = false;
        srcs.forEach(function (st) {
          var a = st.s.actions[step]; if (!a) return; any = true;
          if (st.s.type === "pointer") {
            if (a.type === "pointerMove") { var ox = 0, oy = 0; if (a.origin && a.origin.nodeType === 1) { var c = center(a.origin); ox = c[0]; oy = c[1]; } else if (a.origin === "pointer") { ox = st.x; oy = st.y; } st.x = ox + (a.x || 0); st.y = oy + (a.y || 0); var t = document.elementFromPoint(st.x, st.y) || document.documentElement; fire(t, "pointermove", st.x, st.y, 0, st.down, true); fire(t, "mousemove", st.x, st.y, 0, st.down); }
            else if (a.type === "pointerDown") { var t2 = document.elementFromPoint(st.x, st.y) || document.documentElement; st.target = t2; st.down = 1; fire(t2, "pointerdown", st.x, st.y, a.button || 0, 1, true); if (fire(t2, "mousedown", st.x, st.y, a.button || 0, 1)) { var f = t2; while (f && !(f.focus && f.tabIndex >= 0)) f = f.parentNode; if (f && f.focus) f.focus(); else if (document.activeElement && document.activeElement.blur) document.activeElement.blur(); } }
            else if (a.type === "pointerUp") { var t3 = document.elementFromPoint(st.x, st.y) || document.documentElement; st.down = 0; fire(t3, "pointerup", st.x, st.y, a.button || 0, 0, true); fire(t3, "mouseup", st.x, st.y, a.button || 0, 0); if (st.target === t3 || (st.target && st.target.contains(t3))) { var ct = t3; if (st.target !== t3) ct = st.target.contains(t3) ? st.target : t3; if ((a.button || 0) === 0 && ct.click) ct.click(); else { var ce2 = new MouseEvent("click", {bubbles: true, cancelable: true, composed: true, clientX: st.x, clientY: st.y, button: a.button || 0, view: window}); Object.defineProperty(ce2, "isTrusted", {value: true}); ct.dispatchEvent(ce2); } } }
          } else if (st.s.type === "key") {
            var tt = document.activeElement || document.body;
            if (a.type === "keyDown") { var k = a.value in KEYS ? KEYS[a.value] : a.value; if (k !== null) key(tt, k, true); }
            else if (a.type === "keyUp") { var k2 = a.value in KEYS ? KEYS[a.value] : a.value; if (k2 !== null) key(tt, k2, false); }
          }
        });
        step++;
        if (srcs.some(function (st) { return st.s.actions[step]; })) setTimeout(run, 0); else setTimeout(resolve, 0);
      }
      run();
    });
  };
})();
"""
ROOT = os.path.abspath(sys.argv[1])

class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a):
        super().__init__(*a, directory=ROOT)

    def log_message(self, *a):
        pass

    def send(self, body, ctype):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def py_handler(self):
        path = urllib.parse.unquote(self.path.split("?")[0])
        if path.endswith(".py"):
            f = os.path.join(ROOT, path.lstrip("/"))
            if os.path.isfile(f) and os.path.realpath(f).startswith(ROOT):
                wpt_handlers.run(self, f, ROOT)
                return True
        return False

    def end_headers(self):
        if getattr(self, "extra_headers", None):
            names = {k.lower() for k, _ in self.extra_headers}
            for k, v in self.extra_headers:
                self.send_header(k, v)
            self.extra_headers = None
        super().end_headers()

    def serve_dynamic(self, f, pp, sub):
        with open(f, "rb") as fh:
            body = fh.read()
        status = 200
        headers = []
        for n, a in pp:
            if n == "status" and a:
                status = int(a[0])
            elif n == "header" and len(a) >= 2:
                headers.append((a[0], a[1]))
        if sub:
            body = wpt_handlers.substitute(body.decode("utf-8", "replace"), self).encode("utf-8")
        ctype = self.guess_type(f)
        self.send_response(status)
        names = set()
        for k, v in headers + (self.extra_headers or []):
            names.add(k.lower())
            self.send_header(k, v)
        self.extra_headers = None
        if "content-type" not in names:
            self.send_header("Content-Type", ctype if not ctype.startswith("text/") else ctype + "; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        super().end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_POST(self):
        if not self.py_handler():
            self.send_error(405)

    do_PUT = do_DELETE = do_PATCH = do_POST

    def do_OPTIONS(self):
        if not self.py_handler():
            self.send_response(204)
            self.send_header("Allow", "GET, HEAD, OPTIONS")
            self.end_headers()

    def do_GET(self):
        if self.py_handler():
            return
        path = self.path.split("?")[0]
        f = self.translate_path(path)
        if os.path.isfile(f):
            self.extra_headers = wpt_handlers.headers_file(f)
            pp = wpt_handlers.pipes(urllib.parse.urlsplit(self.path).query)
            sub = ".sub." in os.path.basename(f) or any(n == "sub" for n, _ in pp)
            if pp or sub:
                return self.serve_dynamic(f, pp, sub)
        if path == "/resources/testharnessreport.js":
            return self.send(REPORT, "text/javascript")
        if path == "/resources/testdriver-vendor.js":
            return self.send(VENDOR, "text/javascript")
        for suffix, js in ((".any.html", ".any.js"), (".window.html", ".window.js")):
            if path.endswith(suffix):
                src = self.translate_path(path[: -len(suffix)] + js)
                if os.path.isfile(src):
                    with open(src, encoding="utf-8", errors="replace") as f:
                        meta = [l.split("script=", 1)[1].strip() for l in f if l.startswith("// META: script=")]
                    tags = "".join('<script src="%s"></script>' % m.replace('"', "%22") for m in meta)
                    page = ('<!doctype html><meta charset=utf-8><script src="/resources/testharness.js"></script>'
                            '<script src="/resources/testharnessreport.js"></script>%s<div id=log></div><script src="%s"></script>'
                            % (tags, path[: -len(suffix)] + js))
                    return self.send(page.encode(), "text/html; charset=utf-8")
        return super().do_GET()

import threading
base = int(sys.argv[2]) if len(sys.argv) > 2 else 8099
servers = []
for addr in ("127.0.0.1", "127.0.0.2", "127.0.0.3", "127.0.0.4", "127.0.0.5"):
    for port in (base, base + 1):
        try:
            servers.append(http.server.ThreadingHTTPServer((addr, port), H))
        except OSError:
            pass
for srv in servers[1:]:
    threading.Thread(target=srv.serve_forever, daemon=True).start()
servers[0].serve_forever()
