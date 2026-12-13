#!/usr/bin/env python3
import subprocess, sys, os, tempfile, re, json
src = sys.argv[1]; w = int(sys.argv[2]) if len(sys.argv) > 2 else 800; h = int(sys.argv[3]) if len(sys.argv) > 3 else 600
html = open(src, encoding='utf-8', errors='replace').read()
js = """<script id="__rects">(function(){var out=[];var all=document.getElementsByTagName('*');for(var i=0;i<all.length;i++){var e=all[i];if(e.id=='__rects')continue;var rs=e.getClientRects();var x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;for(var j=0;j<rs.length;j++){var r=rs[j];if(r.width==0&&r.height==0&&rs.length>1)continue;x0=Math.min(x0,r.left);y0=Math.min(y0,r.top);x1=Math.max(x1,r.right);y1=Math.max(y1,r.bottom);}
if(x0>1e8){x0=y0=x1=y1=0}else{x0+=window.pageXOffset;x1+=window.pageXOffset;y0+=window.pageYOffset;y1+=window.pageYOffset}
out.push([e.tagName.toLowerCase(),x0,y0,x1-x0,y1-y0]);}
document.documentElement.setAttribute('data-vp',window.innerWidth+' '+window.innerHeight);document.documentElement.setAttribute('data-rects',JSON.stringify(out));})();</script>"""
d = tempfile.mkdtemp(prefix='rects', dir=os.path.dirname(os.path.abspath(src)))
p = os.path.join(d, 'x.html')
m = re.search(r'</html\s*>\s*$', html, re.I)
open(p, 'w', encoding='utf-8').write(html + js)
env = dict(os.environ, FONTCONFIG_FILE=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fonts.conf'))
r = subprocess.run(['chromium', '--headless', '--no-sandbox', '--disable-gpu', '--hide-scrollbars', '--virtual-time-budget=2000', '--window-size=%d,%d' % (w, h), '--dump-dom', 'file://' + p], capture_output=True, timeout=60, env=env)
dom = r.stdout.decode('utf-8', 'replace')
mm = re.search(r'data-rects="([^"]*)"', dom); vp = re.search(r'data-vp="([^"]*)"', dom)
os.unlink(p); os.rmdir(d)
if not mm: sys.exit('no rects')
import html as H
data = json.loads(H.unescape(mm.group(1)))
if os.environ.get('VP') and vp: print('#vp ' + vp.group(1))
for i, (t, x, y, ww, hh) in enumerate(data):
    print('%d %s %.2f %.2f %.2f %.2f' % (i, t, x, y, ww, hh))
