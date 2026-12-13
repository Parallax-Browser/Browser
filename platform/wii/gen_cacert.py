#!/usr/bin/env python3
import sys
data = open(sys.argv[1], 'rb').read()
keep, on = [], False
for line in data.splitlines():
    if line.startswith(b'-----BEGIN CERTIFICATE'): on = True
    if on: keep.append(line)
    if line.startswith(b'-----END CERTIFICATE'): on = False
data = b'\n'.join(keep) + b'\n\0'
print('const unsigned char plat_ca_pem[] = {')
for i in range(0, len(data), 20): print(','.join(str(b) for b in data[i:i+20]) + ',')
print('};\nconst unsigned int plat_ca_pem_size = sizeof plat_ca_pem;')
