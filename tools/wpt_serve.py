#!/usr/bin/env python3
import http.server, os, sys

REPORT = b"""setup({output: false});
add_completion_callback(function (tests, status) {
  var p = 0, f = [];
  for (var i = 0; i < tests.length; i++) { if (tests[i].status === 0) p++; else if (f.length < 4) f.push(tests[i].name + ": " + tests[i].message); }
  window.__tests = tests;
  window.__wpt = [status.status, p, tests.length, (f.join(" | ") + " " + (status.message || "")).replace(/\\s+/g, " ").slice(0, 400)].join("\\t");
});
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

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/resources/testharnessreport.js":
            return self.send(REPORT, "text/javascript")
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

http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[2]) if len(sys.argv) > 2 else 8099), H).serve_forever()
