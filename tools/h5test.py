#!/usr/bin/env python3
import glob, os, subprocess, sys
root = sys.argv[1]; verbose = sys.argv[3] if len(sys.argv) > 3 else None
total = passed = 0; per = {}
for path in sorted(glob.glob(os.path.join(root, '*.dat'))):
    name = os.path.basename(path)[:-4]
    text = open(path, encoding='utf-8', errors='surrogateescape', newline='').read()
    cases = []
    for block in ('\n' + text).split('\n#data\n')[1:]:
        lines = block.split('\n')
        try: e = next(i for i, l in enumerate(lines) if l in ('#errors',))
        except StopIteration: continue
        data = '\n'.join(lines[:e]); ctx = ''
        d = lines.index('#document') if '#document' in lines else None
        if d is None: continue
        if '#document-fragment' in lines: ctx = lines[lines.index('#document-fragment') + 1]
        if '#script-on' in lines: continue
        doc = lines[d + 1:]
        if '#description' in doc: doc = doc[:doc.index('#description')]
        while doc and doc[-1] == '': doc.pop()
        cases.append((ctx, data, '\n'.join(doc)))
    ok = 0
    for ctx, data, want in cases:
        inp = (ctx + '\x1f' + data + '\x1e').encode('utf-8', 'surrogateescape')
        try: out = subprocess.run(['build/h5tree'], input=inp, capture_output=True, timeout=5).stdout
        except subprocess.TimeoutExpired: out = b''
        got = out.decode('utf-8', 'surrogateescape').rstrip('\x1e').rstrip('\n')
        want = want.rstrip('\n')
        if got == want: ok += 1
        elif verbose == name: print('--- input:', repr(data[:200]), 'ctx=' + ctx, '\n--- want:\n' + want[:700], '\n--- got:\n' + got[:700])
    per[name] = (ok, len(cases)); total += len(cases); passed += ok
for k, (o, n) in sorted(per.items(), key=lambda kv: kv[1][0] - kv[1][1])[:24]: print(f'  {k}: {o}/{n}')
print(f'tree-construction: {passed}/{total} passed')
