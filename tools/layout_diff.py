#!/usr/bin/env python3
import subprocess, sys, os
tol = float(os.environ.get('TOL', '1.0')); W = os.environ.get('W', '800'); H = os.environ.get('H', '600'); verbose = os.environ.get('V')
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.dirname(here)
bad = 0
for f in sys.argv[1:]:
    ref = subprocess.run([sys.executable, here + '/chrome_rects.py', f, W, H], capture_output=True, text=True, env=dict(os.environ, VP='1')).stdout.strip().splitlines()
    vw, vh = ref[0].split()[1:3] if ref and ref[0].startswith('#vp') else (W, H); ref = [l for l in ref if not l.startswith('#')]
    mine = subprocess.run([root + '/build/render', f, '--dump', vw, vh], capture_output=True, text=True).stdout.strip().splitlines()
    nbad = 0
    for a, b in zip(mine, ref):
        ia, ta, *va = a.split(); ib, tb, *vb = b.split()
        va = list(map(float, va)); vb = list(map(float, vb))
        if tb in ('head', 'title', 'meta', 'link', 'style', 'script', 'base', 'br', 'wbr') or (vb[2] == 0 and vb[3] == 0 and va[2] == 0 and va[3] == 0): continue
        if any(abs(x - y) > tol for x, y in zip(va, vb)):
            nbad += 1
            if nbad <= int(os.environ.get('MAXP', '8')): print('  %s #%s %s mine=%s chrome=%s' % (os.path.basename(f), ia, ta, ['%.1f' % x for x in va], ['%.1f' % x for x in vb]))
    if len(mine) != len(ref): print('  %s: element count differs mine=%d chrome=%d' % (f, len(mine), len(ref))); nbad += 1
    print('%s: %s (%d diffs of %d)' % (os.path.basename(f), 'OK' if not nbad else 'DIFF', nbad, len(ref))); bad += nbad > 0
sys.exit(1 if bad else 0)
