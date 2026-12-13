#!/bin/sh
f=$1; W=${W:-800}; H=${H:-600}
./build/render "$f" --dump $W $H > /tmp/ld_mine.txt
python3 tools/chrome_rects.py "$f" $W $H > /tmp/ld_ref.txt
paste -d'|' /tmp/ld_mine.txt /tmp/ld_ref.txt | awk -F'|' '{split($1,a," ");split($2,b," ");d=0;for(i=3;i<=6;i++){x=a[i]-b[i];if(x<0)x=-x;if(x>1)d=1} printf "%s %-6s mine %7s %7s %7s %7s | chrome %7s %7s %7s %7s\n",(d?"!!":"  "),a[2],a[3],a[4],a[5],a[6],b[3],b[4],b[5],b[6]}'
