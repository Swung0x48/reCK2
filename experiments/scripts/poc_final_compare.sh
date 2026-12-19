#!/bin/sh
# Final correctness matrix (poc_final_check.ps1): every configuration against the interpreter's run of the same
# journal: the per-call state hash file byte for byte, the physics journal tick by tick, the self-check counters.
cd D:/repos/ck-engine-perf/poc/${1:-final} || exit 1
for S in session_1_level6_20261108121950 session_2_level7_20261108123101 session_1_level8_20261108124602 session_2_level13_20261108143350; do
  base=f_m0_o0_e0_$S
  echo "== $S: $(wc -l < $base.hash) calls hashed"
  for f in f_m*_$S.hash; do
    c=${f%_$S.hash}; c=${c#f_}
    [ "$c" = m0_o0_e0 ] && continue
    if cmp -s $base.hash $f; then h="hash same"; else h="HASH DIFFERS"; fi
    j=$(python ../../rw_same.py $base.bmjs f_${c}_$S.bmjs 2>&1 | sed 's/.*common \([0-9]*\), differing \([0-9]*\).*/ticks \1 differing \2/')
    st=$(grep "ck compact: opt" f_${c}_$S.err | sed 's/ck compact: //; s/ guardfails.*//')
    echo "  $c: $h; $j; $st"
  done
done
