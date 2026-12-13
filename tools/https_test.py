#!/usr/bin/env python3
import http.server, ssl, subprocess, threading, os, sys, tempfile, shutil

tmp = tempfile.mkdtemp()
def run(*a): subprocess.run(a, check=True, capture_output=True, cwd=tmp)
run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1', '-subj', '/CN=parallax-test-ca', '-keyout', 'ca.key', '-out', 'ca.pem', '-addext', 'basicConstraints=critical,CA:TRUE')
run('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost', '-keyout', 'srv.key', '-out', 'srv.csr')
open(tmp + '/ext', 'w').write('subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\n')
run('openssl', 'x509', '-req', '-in', 'srv.csr', '-CA', 'ca.pem', '-CAkey', 'ca.key', '-CAcreateserial', '-days', '1', '-extfile', 'ext', '-out', 'srv.pem')
seen = []
agents = []
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def send(self, code, body=b'', ctype='text/html', extra=(), chunked=False):
        self.send_response(code); self.send_header('Content-Type', ctype); self.send_header('Connection', 'close')
        for k, v in extra: self.send_header(k, v)
        if chunked: self.send_header('Transfer-Encoding', 'chunked')
        else: self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        if chunked:
            for i in range(0, len(body), 7): p = body[i:i+7]; self.wfile.write(b'%x\r\n%s\r\n' % (len(p), p))
            self.wfile.write(b'0\r\n\r\n')
        else: self.wfile.write(body)
    def do_GET(self):
        seen.append((self.path, self.headers.get('Cookie', ''))); agents.append(self.headers.get('User-Agent', ''))
        if self.path == '/start': self.send(302, extra=[('Location', '/page'), ('Set-Cookie', 'sid=abc; Path=/; HttpOnly'), ('Set-Cookie', 'v=1; Path=/')])
        elif self.path == '/page': self.send(200, b'<link rel=stylesheet href=s.css><script src=j.js></script><script src=file:///etc/hostname></script><body><p id=p>x</p><script>document.getElementById("p").innerHTML="cookie:"+document.cookie+" js:"+window.loaded</script>', chunked=True)
        elif self.path == '/s.css': self.send(200, b'p{width:321px;height:45px}', 'text/css')
        elif self.path == '/j.js': self.send(200, b'window.loaded="ja";', 'text/javascript')
        elif self.path == '/ajax': self.send(200, AJAX.replace(b'OTHER', ('https://127.0.0.1:%d/data' % srv.server_address[1]).encode()))
        elif self.path == '/cors': self.send(200, CORS.replace(b'OTHER', ('https://localhost:%d' % srv2.server_address[1]).encode()))
        elif self.path == '/binary': self.send(200, b'''<body><script>var u=new Uint8Array([9,0,255,128,65,9]).subarray(1,5);fetch('/bin1',{method:'POST',body:u});fetch('/bin2',{method:'POST',body:new Blob([u])});
fetch(new Request('/bin3',{method:'POST',body:u.slice().buffer}));var x=new XMLHttpRequest();x.open('POST','/bin4');x.send(u);var y=new XMLHttpRequest();y.open('POST','/bin5',false);y.send(new Blob([u]))</script>''')
        elif self.path == '/data': self.send(200, b'answer', 'text/plain', extra=[('X-Test', 'ja')])
        elif self.path.startswith('/report'): self.send(200, b'ok', 'text/plain')
        else: self.send(404, b'<p style="width:123px">not here</p>')
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        if self.path.startswith('/bin'): seen.append((self.path, body.hex())); self.send(200, b'ok', 'text/plain'); return
        seen.append((self.path, body.decode() + '|' + self.headers.get('Content-Type', '') + '|' + self.headers.get('X-Eigen', '')))
        self.send(200, b'posted', 'text/plain')
other = []
class O(H):
    def cors(self, code=200):
        q = self.path.split('?')[0]; origin = self.headers.get('Origin', '')
        other.append((self.command, q, self.headers.get('Cookie', ''), origin))
        extra = []
        if q in ('/star', '/pre'): extra = [('Access-Control-Allow-Origin', '*'), ('X-Hidden', '1'), ('X-Shown', '2'), ('Access-Control-Expose-Headers', 'X-Shown')]
        if q == '/cred': extra = [('Access-Control-Allow-Origin', origin), ('Access-Control-Allow-Credentials', 'true')]
        if q == '/pre' and self.command == 'OPTIONS': extra += [('Access-Control-Allow-Methods', 'PUT'), ('Access-Control-Allow-Headers', 'x-token, content-type')]
        self.send(204 if self.command == 'OPTIONS' else code, b'' if self.command == 'OPTIONS' else b'cross', 'text/plain', extra=extra)
    def do_GET(self): self.cors()
    def do_OPTIONS(self): self.cors()
    def do_PUT(self): self.rfile.read(int(self.headers.get('Content-Length', 0))); self.cors()
CORS = b"""<body><script>
document.cookie='own=1'
function rep(s){var r=new XMLHttpRequest();r.open('GET','/report?'+encodeURIComponent(s),false);r.send(null)}
function go(name,method,path,cred,header){var x=new XMLHttpRequest();x.open(method,'OTHER'+path,false);x.withCredentials=cred;if(header)x.setRequestHeader(header,'t');
 var ok=true;x.onerror=function(){ok=false};x.send(method=='PUT'?'body':null);rep(name+':'+(ok&&x.status?x.responseText+':'+x.getResponseHeader('x-hidden')+':'+x.getResponseHeader('x-shown'):'no'))}
go('star','GET','/star',false);go('none','GET','/none',false);go('starcred','GET','/star',true);go('cred','GET','/cred',true);
go('pre','PUT','/pre',false,'X-Token');go('preno','PUT','/pre',false,'X-Other');go('method','DELETE','/pre',false);
fetch('OTHER/star').then(function(r){return r.text()}).then(function(t){rep('fetch:'+t)})
</script>"""
AJAX = b"""<body><script>
function rep(s){var r=new XMLHttpRequest();r.open('GET','/report?'+encodeURIComponent(s),false);r.send(null)}
var a=new XMLHttpRequest(), steps='';
a.onreadystatechange=function(){steps+=a.readyState; if(a.readyState==4){rep('get:'+a.status+':'+a.responseText+':'+a.getResponseHeader('x-test')+':'+steps)
 var b=new XMLHttpRequest(); b.open('POST','/post',false); b.setRequestHeader('Content-Type','application/x-www-form-urlencoded'); b.setRequestHeader('X-Eigen','7'); b.setRequestHeader('Cookie','boese=1'); b.send('k=v'); rep('post:'+b.responseText)
 var c=new XMLHttpRequest(); c.onerror=function(){rep('foreign:blocked')}; c.onload=function(){rep('foreign:read')}; c.open('GET','OTHER'); c.send()}};
a.open('GET','data',true); a.send();
</script>"""
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(tmp + '/srv.pem', tmp + '/srv.key'); srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
srv.handle_error = lambda *a: None
threading.Thread(target=srv.serve_forever, daemon=True).start()
base = 'https://localhost:%d' % srv.server_address[1]
srv2 = http.server.ThreadingHTTPServer(('127.0.0.1', 0), O); srv2.socket = ctx.wrap_socket(srv2.socket, server_side=True); srv2.handle_error = lambda *a: None
threading.Thread(target=srv2.serve_forever, daemon=True).start()
def dump(url, ca=True, extra=(), add={}):
    env = dict(os.environ)
    for k in ('PARALLAX_CA_FILE', 'SSL_BYPASS', 'USERAGENT_OVERRIDE'): env.pop(k, None)
    env.update(add)
    if ca: env['PARALLAX_CA_FILE'] = tmp + '/ca.pem'
    return subprocess.run(['./build/render', url, '--dump', *extra], capture_output=True, text=True, env=env, timeout=60)
ok = True
def check(name, cond):
    global ok; print(('ok   ' if cond else 'FAIL ') + name); ok &= bool(cond)
r = dump(base + '/start'); check('redirect, chunked, CSS over TLS', ' p 8.00 ' in r.stdout and '321.00 45.00' in r.stdout)
check('cookies are sent back', any(p == '/page' and 'sid=abc' in c and 'v=1' in c for p, c in seen))
check('script loaded afterwards', any(p == '/j.js' for p, c in seen))
r = dump(base + '/missing'); check('404 page is shown', '123.00' in r.stdout)
seen.clear(); r = dump(base + '/page', ca=False); check('unknown CA is rejected', r.returncode != 0 and not seen)
r = dump('https://127.0.0.1:%d/page' % srv.server_address[1]); check('wrong host name is rejected', r.returncode != 0)
seen.clear(); dump(base + '/ajax', extra=['--wait', '500']); got = [p for p, c in seen]
check('XMLHttpRequest GET asynchronous with status, header, readyState', '/report?get%3A200%3Aanswer%3Aja%3A1234' in got)
check('XMLHttpRequest POST with own header, without forged cookie', ('/post', 'k=v|application/x-www-form-urlencoded|7') in seen and not any('boese' in c for p, c in seen) and '/report?post%3Aposted' in got)
check('XMLHttpRequest to a foreign origin is blocked', '/report?foreign%3Ablocked' in got and got.count('/data') == 1)
seen.clear(); r = dump(base + '/page', ca=False, add={'SSL_BYPASS': '1'}); check('SSL_BYPASS=1 loads despite an unknown CA and warns', r.returncode == 0 and seen and 'SSL_BYPASS' in r.stderr)
seen.clear(); r = dump(base + '/page', ca=False, add={'SSL_BYPASS': '0'}); check('SSL_BYPASS=0 keeps verifying', r.returncode != 0 and not seen)
agents.clear(); dump(base + '/page', add={'USERAGENT_OVERRIDE': 'Testagent/9'}); check('USERAGENT_OVERRIDE is in every request', len(agents) >= 3 and set(agents) == {'Testagent/9'})
seen.clear(); dump(base + '/cors', extra=['--wait', '500']); got = [p for p, c in seen]
def said(name, text): return '/report?' + name + '%3A' + text in got
check('CORS: allowed by *, only exposed headers readable', said('star', 'cross%3Anull%3A2'))
check('CORS: refused without permission', said('none', 'no'))
check('CORS: * does not permit credentials', said('starcred', 'no'))
stars = ['own=1' in c for m, p, c, o in other if p == '/star']
check('CORS: credentials with exact origin, cookies only then', said('cred', 'cross%3Anull%3Anull') and stars == [False, True, False] and all(('own=1' in c) == (p == '/cred') for m, p, c, o in other if p != '/star'))
check('CORS: preflight grants method and header', said('pre', 'cross%3Anull%3A2') and ('OPTIONS', '/pre') in [(m, p) for m, p, c, o in other])
check('CORS: preflight refusal stops the request', said('preno', 'no') and said('method', 'no') and [m for m, p, c, o in other if m == 'PUT'] == ['PUT'])
check('CORS: fetch()', said('fetch', 'cross'))
seen.clear(); dump(base + '/binary', extra=['--wait', '800']); got = dict(seen)
check('binary request bodies arrive unchanged (fetch, Request, XMLHttpRequest)', [got.get('/bin%d' % i) for i in range(1, 6)] == ['00ff8041'] * 5)
srv.shutdown(); srv2.shutdown(); shutil.rmtree(tmp); sys.exit(0 if ok else 1)
