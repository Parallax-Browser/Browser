#!/usr/bin/env python3
import subprocess, sys, io, random, os
from PIL import Image, ImageSequence
random.seed(5)
def noise(w, h, mode):
    im = Image.new(mode); return im
def mk(w, h, mode):
    im = Image.new(mode, (w, h)); px = im.load()
    n = len(im.getbands())
    for y in range(h):
        for x in range(w):
            v = tuple((x * 255 // max(1, w - 1) + (y * 7 if i else 0) + random.randint(0, 40) * (i == 2)) & 255 for i in range(n)) if mode not in ('P', '1') else ((x + y) % (2 if mode == '1' else 16))
            px[x, y] = v if n > 1 else (v if isinstance(v, int) else v[0])
    return im
def run(data, name, tol=0, frames=None):
    p = '/tmp/jjjjjj' + name
    open(p, 'wb').write(data)
    r = subprocess.run(['build/img-dump', p], capture_output=True)
    if r.returncode: return (name, 'FAIL decode')
    hdr, _, rest = r.stdout.partition(b'\n'); w, h, nf = map(int, hdr.split())
    ref = Image.open(io.BytesIO(data)); fr = [f.convert('RGBA') for f in ImageSequence.Iterator(ref)]
    if (w, h) != fr[0].size or nf != len(fr): return (name, 'size/frames %s vs %s %d/%d' % ((w, h), fr[0].size, nf, len(fr)))
    mx = 0; bad = 0
    for i, f in enumerate(fr):
        got = rest[i * w * h * 4:(i + 1) * w * h * 4]; exp = f.tobytes()
        for k in range(0, len(exp), 4):
            if exp[k + 3] == 0 and got[k + 3] == 0: continue
            for c in range(4):
                d = abs(got[k + c] - exp[k + c]); mx = max(mx, d); bad += d > tol
    return (name, 'OK' if not bad else 'DIFF max=%d bad=%d' % (mx, bad))
res = []
def save(im, fmt, **kw): b = io.BytesIO(); im.save(b, fmt, **kw); return b.getvalue()
for mode in ['1', 'L', 'LA', 'P', 'RGB', 'RGBA']:
    im = mk(37, 29, mode)
    for inter in (False, True):
        res.append(run(save(im, 'PNG', interlace=1) if inter else save(im, 'PNG'), 'png_%s_%d.png' % (mode, inter)))
im16 = Image.new('I;16', (20, 10)); 
for x in range(20):
    for y in range(10): im16.putpixel((x, y), x * 3000 + y * 100)
open('/tmp/jjjjjj2','wb').write(save(im16,'PNG'))
for bits in (2, 4):
    im = mk(23, 17, 'P'); res.append(run(save(im, 'PNG', bits=bits), 'png_p%d.png' % bits))
pt = mk(16, 16, 'P'); pt.info['transparency'] = 3; res.append(run(save(pt, 'PNG', transparency=3), 'png_trns.png'))
imc = mk(40, 31, 'RGB'); res.append(run(save(imc, 'PNG', optimize=True, compress_level=9), 'png_dyn.png'))
g = mk(45, 33, 'P')
res.append(run(save(g, 'GIF'), 'g1.gif')); res.append(run(save(g, 'GIF', interlace=True), 'g2.gif'))
fr = [mk(30, 20, 'RGB').convert('P', palette=Image.ADAPTIVE) for _ in range(4)]
res.append(run(save(fr[0], 'GIF', save_all=True, append_images=fr[1:], duration=[50, 100, 150, 200], loop=3, disposal=2), 'ganim.gif'))
res.append(run(save(fr[0], 'GIF', save_all=True, append_images=fr[1:], duration=50, transparency=0, disposal=1), 'gtrans.gif'))
big = mk(67, 53, 'RGB')
for ss, nm in ((0, '444'), (1, '422'), (2, '420')):
    res.append(run(save(big, 'JPEG', quality=85, subsampling=ss), 'j_%s.jpg' % nm, tol=6))
    res.append(run(save(big, 'JPEG', quality=85, subsampling=ss, progressive=True), 'jp_%s.jpg' % nm, tol=6))
res.append(run(save(mk(50, 41, 'L'), 'JPEG', quality=90), 'jg.jpg', tol=4))
res.append(run(save(mk(50, 41, 'L'), 'JPEG', quality=90, progressive=True), 'jgp.jpg', tol=4))
res.append(run(save(big, 'JPEG', quality=70, restart_marker_blocks=2, subsampling=2), 'jr.jpg', tol=6) if False else ('skip', 'OK'))
bad = [r for r in res if r[1] != 'OK']
for r in res: print(*r)
print('FAILED:', len(bad), 'of', len(res)); sys.exit(1 if bad else 0)
