import os, sys, types, threading, json, urllib.parse, http.cookies


def isomorphic_decode(b):
    return b.decode("iso-8859-1") if isinstance(b, (bytes, bytearray)) else b


def isomorphic_encode(s):
    return s.encode("iso-8859-1") if isinstance(s, str) else bytes(s)


def b(x):
    if isinstance(x, (bytes, bytearray)):
        return bytes(x)
    return str(x).encode("utf-8", "surrogateescape")


class MultiDict(dict):
    def first(self, key, default=None):
        v = dict.get(self, b(key))
        return v[0] if v else default

    def last(self, key, default=None):
        v = dict.get(self, b(key))
        return v[-1] if v else default

    def get(self, key, default=None):
        v = dict.get(self, b(key))
        return v[-1] if v else default

    def get_list(self, key):
        return list(dict.get(self, b(key), []))

    def __getitem__(self, key):
        v = dict.get(self, b(key))
        if not v:
            raise KeyError(key)
        return v[-1]

    def __contains__(self, key):
        return dict.__contains__(self, b(key))

    def add(self, key, value):
        self.setdefault(b(key), []).append(b(value))

    def items(self):
        return [(k, v[-1]) for k, v in dict.items(self)]

    def keys(self):
        return list(dict.keys(self))


def parse_query(q, enc="utf-8"):
    m = MultiDict()
    for part in q.split("&"):
        if not part:
            continue
        k, _, v = part.partition("=")
        k = urllib.parse.unquote_to_bytes(k.replace("+", " "))
        v = urllib.parse.unquote_to_bytes(v.replace("+", " "))
        dict.setdefault(m, k, []).append(v)
    return m


class Headers:
    def __init__(self, items=()):
        self.items_ = []
        for k, v in items:
            self.items_.append((b(k), b(v)))

    def _find(self, key):
        key = b(key).lower()
        return [(k, v) for k, v in self.items_ if k.lower() == key]

    def get(self, key, default=None):
        r = self._find(key)
        if not r:
            return default
        return b",".join(v for _, v in r) if len(r) > 1 else r[0][1]

    def __getitem__(self, key):
        r = self._find(key)
        if not r:
            raise KeyError(key)
        return self.get(key)

    def __contains__(self, key):
        return bool(self._find(key))

    def get_list(self, key):
        return [v for _, v in self._find(key)]

    def __iter__(self):
        return iter([k for k, _ in self.items_])

    def items(self):
        return list(self.items_)

    def keys(self):
        return [k for k, _ in self.items_]

    def raw_items(self):
        return [(k.decode("latin-1"), v.decode("latin-1")) for k, v in self.items_]


class ResponseHeaders(Headers):
    def set(self, key, value):
        low = b(key).lower()
        self.items_ = [(k, v) for k, v in self.items_ if k.lower() != low]
        self.items_.append((b(key), b(value)))

    def __setitem__(self, key, value):
        self.set(key, value)

    def append(self, key, value):
        self.items_.append((b(key), b(value)))

    def update(self, other):
        for k, v in (other.items() if hasattr(other, "items") else other):
            self.set(k, v)

    def __delitem__(self, key):
        low = b(key).lower()
        self.items_ = [(k, v) for k, v in self.items_ if k.lower() != low]


class Cookie:
    def __init__(self, v):
        self.value = v.encode() if isinstance(v, str) else v


class Stash:
    def __init__(self):
        self.d = {}
        self.lock = threading.Lock()

    def put(self, key, value, path=None):
        with self.lock:
            self.d[(str(path), str(key))] = value

    def take(self, key, path=None):
        with self.lock:
            return self.d.pop((str(path), str(key)), None)

    def set_default(self, key, value, path=None):
        with self.lock:
            return self.d.setdefault((str(path), str(key)), value)


class Server:
    def __init__(self, stash, port):
        self.stash = stash
        self.config = {"browser_host": "127.0.0.1", "domains": {"": "127.0.0.1"}, "ports": {"http": [port]}}


class Request:
    def __init__(self, h, root, stash):
        u = urllib.parse.urlsplit(h.path)
        self.method = h.command
        self.url = "http://%s%s" % (h.headers.get("Host", "127.0.0.1"), h.path)
        self.url_parts = types.SimpleNamespace(scheme="http", netloc=h.headers.get("Host", ""), path=u.path, query=u.query, hostname="127.0.0.1", port=h.server.server_address[1], geturl=lambda: self.url)
        self.request_path = u.path
        self.raw_headers = Headers([(k, v) for k, v in h.headers.items()])
        self.headers = self.raw_headers
        n = int(h.headers.get("Content-Length") or 0)
        self.body = h.rfile.read(n) if n else b""
        self.GET = parse_query(u.query)
        ct = h.headers.get("Content-Type", "")
        self.POST = parse_query(self.body.decode("latin-1")) if "x-www-form-urlencoded" in ct else MultiDict()
        self.cookies = {}
        for part in h.headers.get("Cookie", "").split(";"):
            if "=" in part:
                k, _, v = part.strip().partition("=")
                self.cookies[k.encode()] = Cookie(v)
        a = h.headers.get("Authorization", "")
        self.auth = types.SimpleNamespace(username=None, password=None)
        self.server = Server(stash, h.server.server_address[1])
        self.doc_root = root
        self.protocol_version = "HTTP/1.1"
        self.route_match = {}
        self.client_address = h.client_address


class Writer:
    def __init__(self, h, resp):
        self.h = h
        self.resp = resp
        self.resp.writer_used = False

    def write_status(self, code, message=None):
        self.resp.writer_used = True
        self.h.send_response_only(code, message)

    def write_header(self, k, v):
        self.h.send_header(k if isinstance(k, str) else k.decode("latin-1"), v if isinstance(v, str) else v.decode("latin-1"))

    def end_headers(self):
        self.h.end_headers()

    def write_content(self, data):
        self.h.wfile.write(b(data))
        self.h.wfile.flush()

    def write(self, data):
        self.write_content(data)

    def flush(self):
        self.h.wfile.flush()


class Response:
    def __init__(self, h):
        self.status = 200
        self.headers = ResponseHeaders()
        self.content = b""
        self.cookies = []
        self.writer = Writer(h, self)
        self.writer_used = False

    def set_cookie(self, name, value, **kw):
        c = "%s=%s" % (isomorphic_decode(b(name)), isomorphic_decode(b(value)))
        if kw.get("path"):
            c += "; Path=" + kw["path"]
        self.cookies.append(c)

    def delete_cookie(self, name, path="/"):
        self.cookies.append("%s=; Path=%s; Max-Age=0" % (isomorphic_decode(b(name)), path))


class HTTPException(Exception):
    def __init__(self, code, message=""):
        super().__init__(message)
        self.code = code
        self.message = message


def json_handler(f):
    def inner(request, response):
        r = f(request, response)
        if isinstance(r, tuple):
            r = r[-1]
        response.headers.set("Content-Type", "application/json")
        return json.dumps(r)
    return inner


def install():
    pkg = types.ModuleType("wptserve")
    pkg.__path__ = []
    utils = types.ModuleType("wptserve.utils")
    utils.isomorphic_decode = isomorphic_decode
    utils.isomorphic_encode = isomorphic_encode
    stash_m = types.ModuleType("wptserve.stash")
    stash_m.Stash = Stash
    handlers = types.ModuleType("wptserve.handlers")
    handlers.json_handler = json_handler
    handlers.HTTPException = HTTPException
    resp_m = types.ModuleType("wptserve.response")
    resp_m.Response = Response
    pkg.utils, pkg.stash, pkg.handlers, pkg.response = utils, stash_m, handlers, resp_m
    for name, m in (("wptserve", pkg), ("wptserve.utils", utils), ("wptserve.stash", stash_m), ("wptserve.handlers", handlers), ("wptserve.response", resp_m)):
        sys.modules[name] = m


STASH = Stash()
CACHE = {}


def load(path):
    st = os.stat(path).st_mtime
    c = CACHE.get(path)
    if c and c[0] == st:
        return c[1]
    ns = {"__file__": path, "__name__": "wpt_handler"}
    with open(path, encoding="utf-8", errors="replace") as f:
        exec(compile(f.read(), path, "exec"), ns)
    CACHE[path] = (st, ns)
    return ns


def run(h, path, root):
    ns = load(path)
    main = ns.get("main")
    req = Request(h, root, STASH)
    resp = Response(h)
    try:
        r = main(req, resp)
    except HTTPException as e:
        h.send_error(e.code, e.message)
        return
    except Exception as e:
        body = ("handler error: %r" % (e,)).encode()
        h.send_response(500)
        h.send_header("Content-Length", str(len(body)))
        h.end_headers()
        h.wfile.write(body)
        return
    if resp.writer_used:
        return
    status, content = resp.status, resp.content
    if isinstance(r, tuple):
        if len(r) == 3:
            status, hdrs, content = r
        elif len(r) == 2:
            hdrs, content = r
        else:
            hdrs, content = [], r[0]
        if isinstance(status, tuple):
            status = status[0]
        for k, v in (hdrs.items() if hasattr(hdrs, "items") else hdrs):
            resp.headers.set(k, v)
    elif r is not None:
        content = r
    if isinstance(resp.status, tuple):
        status = resp.status[0]
    elif status == 200:
        status = resp.status
    body = content.encode("utf-8") if isinstance(content, str) else (b"" if content is None else bytes(content))
    h.send_response(int(status))
    names = set()
    for k, v in resp.headers.items():
        names.add(k.lower())
        h.send_header(k.decode("latin-1"), v.decode("latin-1"))
    for c in resp.cookies:
        h.send_header("Set-Cookie", c)
    if b"content-type" not in names:
        h.send_header("Content-Type", "text/html")
    if b"content-length" not in names:
        h.send_header("Content-Length", str(len(body)))
    h.end_headers()
    if h.command != "HEAD":
        h.wfile.write(body)


def headers_file(path):
    out = []
    for p in (path + ".headers", os.path.join(os.path.dirname(path), "__dir__.headers")):
        if os.path.isfile(p):
            with open(p, encoding="utf-8", errors="replace") as f:
                for line in f:
                    if ":" in line:
                        k, _, v = line.partition(":")
                        out.append((k.strip(), v.strip()))
    return out


HOSTS = {"www": "localhost", "www1": "127.0.0.2", "www2": "127.0.0.3", "天気の良い日": "127.0.0.4", "élève": "127.0.0.5", "": "127.0.0.1"}


def substitute(text, h):
    import re
    host = h.headers.get("Host", "127.0.0.1:8099")
    name, _, port = host.partition(":")
    u = urllib.parse.urlsplit(h.path)
    own = int(port or 80)
    ports = [8099, 8100]

    def val(expr):
        e = expr.strip()
        if e == "host":
            return "127.0.0.1"
        m = re.fullmatch(r"domains\[(.*)\]", e)
        if m:
            return HOSTS.get(m.group(1), "127.0.0.1")
        m = re.fullmatch(r"hosts\[(.*)\]\[(.*)\]", e)
        if m:
            return HOSTS.get(m.group(2), "127.0.0.1")
        m = re.fullmatch(r"ports\[(\w+)\]\[(\d+)\]", e)
        if m:
            i = int(m.group(2))
            return str(ports[i] if m.group(1) == "http" and i < len(ports) else 8443 + i)
        m = re.fullmatch(r"location\[(\w+)\]", e)
        if m:
            k = m.group(1)
            return {"host": host, "hostname": name, "port": str(own), "scheme": "http", "pathname": u.path, "query": ("?" + u.query) if u.query else "", "href": "http://%s%s" % (host, h.path), "origin": "http://" + host}.get(k, "")
        return ""
    return re.sub(r"\{\{(.*?)\}\}", lambda m: val(m.group(1)), text)


def pipes(query):
    out = []
    for q in query.split("&"):
        if q.startswith("pipe="):
            for part in urllib.parse.unquote(q[5:]).split("|"):
                import re
                m = re.fullmatch(r"(\w+)(?:\((.*)\))?", part)
                if m:
                    args = [a.replace("\\,", ",") for a in re.split(r"(?<!\\),", m.group(2) or "")] if m.group(2) is not None else []
                    out.append((m.group(1), args))
    return out
