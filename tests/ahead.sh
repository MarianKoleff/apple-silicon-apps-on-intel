#!/bin/bash
# The lists of blocks that are translated ahead (runtime/src/ahead.inc): ahead.sh HAO
# The answers of an Intel build, of a first run that learns a list, of runs that use it, side by side, and of runs with damaged lists must be the same.
set -uo pipefail
hao=$1; t="$(cd "$(dirname "$0")" && pwd)"; w=$(mktemp -d); trap 'rm -rf "${w:?}"' EXIT; cd "$w" || exit 1
"${PYTHON:-python3}" "$t/ahead.py" source 3000 > a.c
for a in arm64 x86_64; do
    (clang -w -O1 -ffp-contract=off -arch $a -DLIB=1 -DSUM=lib_sum -dynamiclib a.c -o l_$a.dylib && codesign -f -s - l_$a.dylib) 2>/dev/null &
    (clang -w -O1 -ffp-contract=off -arch $a -DLIB=0 -DSUM=own_sum a.c -o p_$a && codesign -f -s - p_$a) 2>/dev/null &
done; wait
want=$(./p_x86_64 ./l_x86_64.dylib); [[ "$want" == *"signals 1" ]] || { echo "ahead: the Intel build failed"; exit 1; }
run() { HAO_AHEAD="$w/$1" perl -e 'alarm 30; exec @ARGV' "$hao" --stats ./p_arm64 ./l_arm64.dylib ${2:-0} > out.$3 2>&1; }
blocks() { grep -o 'ahead_blocks=[0-9]*' out.$1 | cut -d= -f2; }
judge() { # RUN, at least so many blocks ahead, at most
    local b; b=$(blocks $1); grep -qxF "$want" out.$1 && [[ -n $b ]] && (( b >= $2 && b <= $3 )) || { echo "ahead: run $1 wrong, $b blocks ahead"; grep -v '^hao' out.$1 | tail -3; bad=1; }
}
bad=0; mkdir list; run list 4 first; judge first 0 0
f=$(ls list/* 2>/dev/null | head -1); [[ -s $f ]] || { echo "ahead: no list was written"; exit 1; }
for h in cut flip shift random other; do cp -R list $h; "${PYTHON:-python3}" "$t/ahead.py" damage $h/* $h; done
for k in 1 2 3 4 5 6; do run list 0 $k & done; wait
for h in cut flip shift random other; do run $h 0 $h & done; wait
for k in 1 2 3 4 5 6; do judge $k 2000 9999999; done; judge cut 0 0; judge flip 0 0; judge shift 0 9999999; judge random 0 9999999; judge other 0 9999999
# marking what ran must not cost threads that share a loop more than a little
clang -w -O1 -arch arm64 "$t/crowd.c" -o crowd && codesign -f -s - crowd 2>/dev/null; mkdir marks
crowd() { local k b=999999 v; for k in 1 2 3; do v=$(env "$1" perl -e 'alarm 60; exec @ARGV' "$hao" ./crowd 2>/dev/null | sed -n 's/^crowd //p'); [[ -n $v ]] && (( v < b )) && b=$v; done; echo $b; }
with=$(crowd HAO_AHEAD="$w/marks"); without=$(crowd HAO_NO_AHEAD=1)
(( without < 999999 && with < 2 * without )) || { echo "ahead: threads that mark the same blocks: $with ms, without marks $without ms"; bad=1; }
[[ $bad == 0 ]] && echo "ahead ok: $(blocks 1) blocks ahead, damaged lists $(blocks shift) $(blocks random) $(blocks other)"
