#!/usr/bin/env python3
import json, random, subprocess, sys, tempfile, os, re
N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
BLOCK = "p div h1 h2 h3 ul ol li dl dt dd pre blockquote address center form fieldset hr table".split()
TABLE = "table tbody thead tfoot tr td th caption colgroup col".split()
INLINE = "b i u em strong a font span big small tt code s strike sub sup nobr q cite abbr".split()
OTHER = "option optgroup textarea button label legend img br input object applet map area marquee iframe noscript script style title".split()
TAGS = BLOCK + TABLE * 2 + INLINE * 2 + OTHER
def tag():
    t = random.choice(TAGS)
    attrs = ''
    if random.random() < .2: attrs = ' class="c%d"' % random.randint(1, 3)
    if t == 'a' and random.random() < .5: attrs += ' href="x"'
    if t == 'input': attrs += ' type="text"'
    return t, attrs
def gen():
    out = []; open_ = []
    for _ in range(random.randint(1, 14)):
        r = random.random()
        if r < .45:
            t, a = tag(); out.append('<%s%s>' % (t, a)); open_.append(t)
        elif r < .75:
            if open_ and random.random() < .6: t = open_.pop(random.randrange(len(open_))) if random.random() < .4 else open_.pop()
            else: t = random.choice(TAGS)
            out.append('</%s>' % t)
        elif r < .93: out.append(random.choice(['x', 'text ', ' ', 'a&amp;b', '1 < 2', 'word word']))
        else: out.append(random.choice(['<!-- c -->', '<br>', '<p>', '\n']))
    return ''.join(out)
def gen2():
    g = gen()
    r = random.random()
    if r < .15: g = '<!DOCTYPE html>' + g
    elif r < .25: g = '<!DOCTYPE HTML PUBLIC "-//W3C//DTD HTML 4.01//EN" "http://www.w3.org/TR/html4/strict.dtd">' + g
    elif r < .3: g = '<html><head><meta name=a content=b>' + g
    elif r < .35: g = '<body class=x>' + g + '<body id=y></body></html>'
    return g
cases = [gen2() for _ in range(N)]
cases = [c for c in cases if not re.search(r'<(script|style|iframe|noscript|title|textarea)', c)]
tmp = tempfile.mkdtemp(prefix='treediff')
page = os.path.join(tmp, 'p.html')
js = json.dumps(cases).replace('<', '\\u003c')
open(page, 'w').write('<!DOCTYPE html><meta charset=utf-8><script>var C=%s;var R=C.map(function(s){return new DOMParser().parseFromString(s,"text/html").documentElement.outerHTML});document.write("<script type=application/json id=out>"+JSON.stringify(R).replace(/</g,"\\\\u003c")+"<\\/script>");</script>' % js)
chrome = subprocess.run(['chromium', '--headless', '--no-sandbox', '--disable-gpu', '--dump-dom', 'file://' + page], capture_output=True, text=True, timeout=120).stdout
m = re.search(r'<script type="application/json" id="out">(.*?)</script>', chrome, re.S)
ref = json.loads(m.group(1))
mine = subprocess.run(['./build/tree-dump'], input='\x1e'.join(cases).encode(), capture_output=True).stdout.decode('utf-8', 'replace').split('\x1e')[:len(cases)]
bad = [(c, r, m_) for c, r, m_ in zip(cases, ref, mine) if r != m_]
print('cases %d, mismatches %d' % (len(cases), len(bad)))
for c, r, m_ in bad[:int(os.environ.get('SHOW', 8))]:
    print('IN  :', repr(c)); print('REF :', r); print('MINE:', m_); print()
if os.environ.get('VECTORS'):
    good = [(c, r) for c, r, m_ in zip(cases, ref, mine) if r == m_][:int(os.environ['VECTORS'])]
    def cs(s): return '"' + ''.join('\\%03o' % b if (b < 32 or b > 126 or chr(b) in '"\\?') else chr(b) for b in s.encode()) + '"'
    open(os.environ.get('VOUT', 'tests/tree_vectors.inc'), 'w').write(''.join('{%s,%s},\n' % (cs(c), cs(r)) for c, r in good))
    print('vectors', len(good))
