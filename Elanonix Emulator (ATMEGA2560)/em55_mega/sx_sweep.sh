#!/bin/bash
# usage: sweep.sh image.bin   -> which key/pin presses start a sound
f="$1"
echo "## $(basename $f)"
echo -n "no key: "; ./sx_host "$f" -q -t 4000 | tail -1
for r in 0 1 2 3; do for c in 0 1 2 3; do
  o=$(./sx_host "$f" -q -t 8000 -key $r $c 500 2000 | tail -1); case "$o" in plays=0*) ;; *) echo "matrix row P2.$r / col P3.$c : $o";; esac
done; done
for p in 1 2 3; do for b in 0 1 2 3; do
  o=$(./sx_host "$f" -q -t 8000 -pulse $p $((1<<b)) 500 2000 | tail -1); case "$o" in plays=0*) ;; *) echo "direct P$p.$b high      : $o";; esac
done; done
