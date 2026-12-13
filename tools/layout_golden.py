#!/usr/bin/env python3
import subprocess, sys, os, glob
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.dirname(here); d = root + '/tests/layout'
files = sys.argv[1:] or sorted(glob.glob(d + '/*.html'))
for f in files:
    out = subprocess.run([sys.executable, here + '/chrome_rects.py', f, '800', '600'], capture_output=True, text=True, env=dict(os.environ, VP='1')).stdout
    if not out.strip(): print('FEHLER', f); continue
    open(f[:-5] + '.ref', 'w').write(out)
names = sorted(os.path.basename(f)[:-5] for f in glob.glob(d + '/*.html') if os.path.exists(f[:-5] + '.ref'))
open(d + '/MANIFEST', 'w').write('\n'.join(names) + '\n')
print(len(names), 'references')
