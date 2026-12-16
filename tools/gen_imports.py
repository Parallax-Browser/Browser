import subprocess, sys

nm, module = sys.argv[1], sys.argv[2]
out = subprocess.run([nm, '-u', module], capture_output=True, text=True, check=True).stdout
names = {}
for line in out.split('\n'):
    part = line.split()
    if len(part) == 2:
        names[part[1]] = part[0] in 'wv'
order = sorted(names, key=lambda n: n.encode())
print('typedef struct { const char *name; const void *address; } plx_import;')
for i, n in enumerate(order):
    print('extern char plx_i%d[] __asm__("%s")%s;' % (i, n[7:] if n.startswith('__real_') else n, ' __attribute__((weak))' if names[n] else ''))
print('const plx_import plx_imports[] = {')
for i, n in enumerate(order):
    print('    { "%s", plx_i%d },' % (n, i))
print('};')
print('const unsigned plx_import_count = %d;' % len(order))
