#!/usr/bin/env python3
import sys, html.entities
from fontTools.ttLib import TTFont
D='/usr/share/fonts/liberation/'
FONTS=[('LiberationSans-Regular','sans'),('LiberationSans-Bold','sans-bold'),
       ('LiberationSerif-Regular','serif'),('LiberationSerif-Bold','serif-bold'),
       ('LiberationMono-Regular','mono'),('LiberationMono-Bold','mono-bold')]
GRID=512
cps=set(range(0x20,0x180))-{0x7f}
cps|=set(range(0xa0,0x100))
cps|=set(html.entities.name2codepoint.values())
cps|={0x2013,0x2014,0x2018,0x2019,0x201a,0x201c,0x201d,0x201e,0x2020,0x2021,0x2022,0x2026,0x2030,0x2039,0x203a,0x20ac,0x2122,0xfffd,0x25a1,0x2190,0x2191,0x2192,0x2193,0x25cf,0x25cb,0x25a0,0x2022}
cps={c for c in cps if c<0x10000 and not (0x80<=c<0xa0)}
def varint(n,out):
    while n>=0x80: out.append((n&0x7f)|0x80); n>>=7
    out.append(n)
def zz(v): return (v<<1)^(v>>31) if v<0 else v<<1
blob=bytearray(); out=[]
def emit_font(path,name):
    f=TTFont(D+path+'.ttf'); upm=f['head'].unitsPerEm; cmap=f.getBestCmap(); glyf=f['glyf']; hmtx=f['hmtx']
    hh=f['hhea']; os2=f['OS/2']
    cp_list=[]; offs=[]
    def glyph(gn):
        g=glyf[gn]; adv=int(round(hmtx[gn][0]*2048/upm))
        b=bytearray(); b+= adv.to_bytes(2,'little')
        if g.numberOfContours==0: b.append(0); return b
        coords,ends,flags=g.getCoordinates(glyf)
        b.append(len(ends)); start=0
        for e in ends: varint(e-start+1,b); start=e+1
        px=py=0
        for (x,y),fl in zip(coords,flags):
            X=int(round(x*GRID/upm)); Y=int(round(y*GRID/upm))
            varint((zz(X-px)<<1)|(fl&1),b); varint(zz(Y-py),b); px,py=X,Y
        return b
    for cp in sorted(cps):
        if cp in cmap:
            cp_list.append(cp); offs.append(len(blob)); blob.extend(glyph(cmap[cp]))
    nd=len(blob); blob.extend(glyph('.notdef'))
    asc=int(round(hh.ascent*2048/upm)); desc=int(round(-hh.descent*2048/upm)); gap=int(round(hh.lineGap*2048/upm))
    xh=int(round(getattr(os2,'sxHeight',0)*2048/upm)) or 1024
    return dict(name=name,cps=cp_list,offs=offs,nd=nd,asc=asc,desc=desc,gap=gap,xh=xh)
infos=[emit_font(p,n) for p,n in FONTS]
o=[]
o.append('static const uint8_t font_blob[%d] = {'%len(blob))
for i in range(0,len(blob),24): o.append(','.join(str(x) for x in blob[i:i+24])+',')
o.append('};')
for i,inf in enumerate(infos):
    o.append('static const uint16_t font%d_cp[%d] = {%s};'%(i,len(inf['cps']),','.join(map(str,inf['cps']))))
    o.append('static const uint32_t font%d_off[%d] = {%s};'%(i,len(inf['offs']),','.join(map(str,inf['offs']))))
o.append('static const struct { const uint16_t *cp; const uint32_t *off; uint16_t n; uint32_t notdef; int16_t asc, desc, gap, xh; } font_tab[%d] = {'%len(infos))
for i,inf in enumerate(infos):
    o.append('    { font%d_cp, font%d_off, %d, %d, %d, %d, %d, %d },'%(i,i,len(inf['cps']),inf['nd'],inf['asc'],inf['desc'],inf['gap'],inf['xh']))
o.append('};')
print('\n'.join(o))
sys.stderr.write('blob %d bytes, glyphs/font %d\n'%(len(blob),len(infos[0]['cps'])))
