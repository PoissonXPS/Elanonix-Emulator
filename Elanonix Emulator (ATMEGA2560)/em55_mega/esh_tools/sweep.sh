#!/bin/bash
# usage: sweep.sh image.bin  -> which single-pin presses start a sound
f="$1"
for p in 1 2 3; do for b in 0 1 2 3; do
  o=$(./esh_host "$f" -q -t 12000 -pulse $p $((1<<b)) 500 6000 | tail -1); echo "P$p.$b : $o"
done; done
