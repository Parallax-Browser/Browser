#!/usr/bin/env python3
import os
here = os.path.dirname(os.path.abspath(__file__))
out = []
def table(name, codec, lo, hi):
    vals = []
    for lead in range(lo, hi + 1):
        for trail in range(0x40, 0xff):
            try:
                s = bytes([lead, trail]).decode(codec); v = ord(s) if len(s) == 1 and ord(s) < 0x10000 else 0
            except UnicodeDecodeError: v = 0
            vals.append(v)
    out.append('#define %s_LO 0x%02x\n#define %s_HI 0x%02x' % (name.upper(), lo, name.upper(), hi))
    out.append('static const uint16_t cjk_%s[%d] = {' % (name, len(vals)))
    for i in range(0, len(vals), 24): out.append(','.join(str(v) for v in vals[i:i+24]) + ',')
    out.append('};')
table('sjis', 'cp932', 0x81, 0xfc)
table('gbk', 'gbk', 0x81, 0xfe)
table('big5', 'cp950', 0x81, 0xfe)
table('euckr', 'cp949', 0x81, 0xfe)
open(here + '/../parse/charset_cjk.inc', 'w').write('\n'.join(out) + '\n')
