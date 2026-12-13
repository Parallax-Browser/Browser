#!/bin/sh
LIMIT=${1:-6291456}
SZ=$(cat build/engine.a | wc -c)
echo "engine.a bytes=$SZ limit=$LIMIT"
[ "$SZ" -le "$LIMIT" ] || { echo "BUDGET VERLETZT"; exit 1; }
