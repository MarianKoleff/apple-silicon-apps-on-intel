#!/bin/bash
# Build the test programs as arm64, prepare them like a converted app, run them. Needs build/kit
# (scripts/build.sh kit) and the ARM system libraries (installed by the installer). About half a minute.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"; t="$root/tests"; kit="$root/build/kit"
clt=/Library/Developer/CommandLineTools; export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"
guest="$HOME/Library/Application Support/Intel-Hao-Xcode27"
[[ -f "$kit/bin/libhao.dylib" ]] || { echo "run scripts/build.sh kit first"; exit 1; }
[[ -d "$guest/guest-root/System" ]] || { echo "the ARM system libraries are not installed"; exit 1; }
w=$(mktemp -d); trap 'rm -rf "${w:?}"' EXIT; cd "$w" || exit 1
fail=0
arm() { local o=$1; shift; "$@" -arch arm64 -mmacosx-version-min=11.0 -w -o "$o" || exit 1; codesign -f -s - "$o" 2>/dev/null; }
prepare() { # FILE: the x86_64 stub and the runtime, as in a converted app
    "$clt/usr/bin/python3" "$kit/tools/hao-embed" --in-place --public-entitlements-only --x86-cache /System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld \
        --stub "$kit/bin/hao-stub" --bundle-runtime HaoRuntime "./$1" > "$1.embed" 2>&1 || { cat "$1.embed"; exit 1; }
}
check() { # NAME PATTERN SECONDS COMMAND...
    local n=$1 want=$2 s=$3; shift 3
    local out; out=$(perl -e 'alarm shift; exec @ARGV; die "could not start: $!\n"' "$s" "$@" 2>&1); local rc=$?
    if grep -qE "$want" <<<"$out"; then echo "ok    $n"; else echo "FAIL  $n (exit $rc)"; tail -5 <<<"$out" | cut -c1-200; fail=1; fi
}
count=100
later() { room; count=$((count+1)); (fail=0; "$@") > result.$count 2>&1 & }
expect() { later check "$@"; }
# compiled side by side (a program that fails to build is missed by `prepare` below)
(for f in j2 race churn announce mt al machine page_size pairs branches floats fcmp fpmix; do arm $f clang -O1 "$t/$f.c"; done
arm features clang -O1 -march=armv8.5-a+crypto+sha3+fp16+fp16fml "$t/features.c"
arm plain_ops clang -O1 "$t/plain_ops.c"; clang -arch x86_64 -O2 -w -I"$root/runtime/include" "$t/sysimage.c" "$root/runtime/src/sysimage.c" -framework AppKit -o sysimage
for k in 1 2 $((RANDOM + 3)); do "$clt/usr/bin/python3" "$t/chains.py" $k > chains_$k.c && arm chains_$k clang -O1 -march=armv8.2-a+fp16 chains_$k.c & done
for k in noisy quiet; do a=($RANDOM); [[ $k == quiet ]] && a+=(quiet); "$clt/usr/bin/python3" "$t/fpmodes.py" ${a[@]} > fpmodes_$k.c && arm fpmodes_$k clang -O1 fpmodes_$k.c & done
"$clt/usr/bin/python3" "$t/vectors.py" 1 > vectors.c; arm vectors clang -O1 -march=armv8.2-a+crc vectors.c; arm signal_vectors clang -O1 "$t/signal_vectors.c"
arm libno_table.dylib clang -O1 -DLIB -dynamiclib -Wl,-no_function_starts "$t/no_table.c" -framework CoreFoundation -install_name @loader_path/libno_table.dylib; strip -x libno_table.dylib 2>/dev/null; codesign -f -s - libno_table.dylib 2>/dev/null
arm libwhole.dylib clang -O1 -DLIB -dynamiclib "$t/damaged.c"; arm damaged clang -O1 "$t/damaged.c"
"$clt/usr/bin/python3" - <<'P'
import random
b=open("libwhole.dylib","rb").read(); end=b.rfind(b"\xfa\xde\x0c\xc0")   # the signature: not covered by itself
for k,at in enumerate([5000,end-1,end-4097,end//2]+[random.randrange(4096,end) for _ in range(12)]):
    c=bytearray(b); c[at]^=1<<random.randrange(8); open("bad_%02d.dylib"%k,"wb").write(c)
P
arm no_table clang -O1 "$t/no_table.c" libno_table.dylib -framework CoreFoundation; wait
arm fork_run clang -O1 "$t/fork_run.c"; arm fork_exec clang -O1 "$t/fork_exec.c"; arm spawn clang -O1 "$t/spawn.c"; arm lockdown clang -O1 "$t/lockdown.c"
arm segments clang -O1 "$t/segments.c" -Wl,-segaddr,__FAR,0x110000000; arm divert clang -O1 "$t/divert.c") &
# Go programs, with and without symbols, when a Go compiler is there
(command -v go >/dev/null && for o in go_tasks go_stripped; do f=(); [[ $o == go_stripped ]] && f=(-ldflags "-s -w")
    GOTOOLCHAIN=local GOFLAGS= GOARCH=arm64 CGO_ENABLED=0 go build ${f[@]+"${f[@]}"} -o $o "$t/go_tasks.go" && codesign -f -s - $o 2>/dev/null; done) &
(echo '__attribute__((section("__TEXT,__text"),aligned(16384))) const char thing[16384] = "x"; void other(void) {}' > data_lib.c; echo 'int thing(const int *a, const int *b) { return *a - *b; }' > code_lib.c
for f in data_lib code_lib; do arm $f.dylib clang -O1 -dynamiclib $f.c; done; arm pointers clang -O1 -fobjc-arc "$t/pointers.m" -framework Foundation; arm messages clang -O2 -fno-objc-arc "$t/messages.m" -framework Foundation -L"$SDKROOT/usr/lib/swift" -lswiftCore
for k in 1 2; do "$clt/usr/bin/python3" "$t/callbacks.py" $k 150 > callbacks_$k.m; arm callbacks_$k clang -O1 -fobjc-arc callbacks_$k.m -framework Foundation
clang -w -O1 -fobjc-arc -arch x86_64 callbacks_$k.m -framework Foundation -o callbacks_${k}_native && ./callbacks_${k}_native > callbacks_$k.native; done) &
(arm zone clang -O1 -fobjc-arc "$t/zone.m" -framework Foundation; arm zone2 clang -O1 -fobjc-arc "$t/zone2.m" -framework Foundation
arm zone_speed clang -O1 -fobjc-arc "$t/zone_speed.m" -framework Foundation
arm metal clang -O1 -fobjc-arc "$t/metal.m" -framework Foundation -framework Metal; mv metal metal.plain; arm metal_copies clang -O1 -fobjc-arc "$t/metal_copies.m" -framework Foundation -framework Metal; mv metal_copies metal_copies.plain
arm video_quality clang -O1 "$t/video_quality.m" -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreFoundation
arm cxx clang++ -std=c++17 -O1 "$t/cxx.cpp"
arm lib.dylib clang++ -std=c++17 -O1 -dynamiclib "$t/sandbox_lib.cpp"; arm sandbox clang -O1 "$t/sandbox_main.c" -lsandbox) &
(swiftc -O -target arm64-apple-macos14.0 "$t/float_literal.swift" -o float_literal && codesign -f -s - float_literal 2>/dev/null) &
(swiftc -O -target arm64-apple-macos14.0 "$t/date_components.swift" -o dates && codesign -f -s - dates 2>/dev/null
swiftc -O -target x86_64-apple-macos14.0 "$t/date_components.swift" -o dates_native && ./dates_native > dates.native) &
(swiftc -O -target arm64-apple-macos14.0 "$t/missing_values.swift" -o missing_values && codesign -f -s - missing_values 2>/dev/null) &
("$t/many-types.sh" 400 > many_types.swift; swiftc -Onone -target arm64-apple-macos14.0 many_types.swift -o many_types && codesign -f -s - many_types 2>/dev/null) &
("$t/many-key-paths.sh" > many_key_paths.swift; swiftc -O -target arm64-apple-macos14.0 many_key_paths.swift -o many_key_paths && strip -x many_key_paths 2>/dev/null
codesign -f -s - many_key_paths 2>/dev/null; cp many_key_paths many_key_paths_arm) &
(for o in O Onone; do swiftc -$o -target arm64-apple-macos14.0 "$t/optional_ring.swift" -o ring_$o && codesign -f -s - ring_$o 2>/dev/null; done
swiftc -O -target arm64-apple-macos14.0 "$t/types_in_setup.swift" -o types_in_setup && codesign -f -s - types_in_setup 2>/dev/null
arm struct_results clang -O1 "$t/struct_results.m" -framework Foundation -framework CoreMedia -framework CoreText -framework SceneKit) &
for o in O Onone; do for f in enum_optionals optionals_through; do (
    swiftc -$o -target arm64-apple-macos14.0 "$t/$f.swift" -o ${f}_$o && codesign -f -s - ${f}_$o 2>/dev/null
    [[ $o == Onone ]] || { swiftc -O -target x86_64-apple-macos14.0 "$t/$f.swift" -o ${f}_native && perl -e 'alarm 20; exec @ARGV' ./${f}_native > $f.native; }
) & done; done
for o in O Onone; do (swiftc -$o -target arm64-apple-macos15.0 "$t/async_long.swift" -o async_long_$o && codesign -f -s - async_long_$o 2>/dev/null) & done
(swiftc -O -target x86_64-apple-macos15.0 "$t/async_long.swift" -o async_long_native && perl -e 'alarm 20; exec @ARGV' ./async_long_native > async_long.native
swiftc -O -target arm64-apple-macos14.0 "$t/deep_stack.swift" -o deep_stack && codesign -f -s - deep_stack 2>/dev/null) &
for f in async_values key_paths decode_optional; do (  # each also as Intel, for the right answer
    o=(-O); [[ $f == async_values ]] && o+=(-parse-as-library)
    swiftc "${o[@]}" -target arm64-apple-macos14.0 "$t/$f.swift" -o $f && codesign -f -s - $f 2>/dev/null
    swiftc "${o[@]}" -target x86_64-apple-macos14.0 "$t/$f.swift" -o ${f}_native && perl -e 'alarm 20; exec @ARGV' ./${f}_native > $f.native
) & done
wait
# At most four at a time; results are printed in this order when all have ended
room() { while (( $(jobs -rp | wc -l) >= 4 )); do sleep 0.05; done; }
mkdir -p HaoRuntime; for f in floats fcmp fpmix plain_ops vectors fpmodes_noisy fpmodes_quiet chains_*[0-9]; do cp $f $f.plain; done
for f in j2 race churn announce mt al page_size pairs branches floats fcmp fpmix plain_ops lockdown signal_vectors no_table damaged pointers messages callbacks_1 callbacks_2 zone zone2 zone_speed video_quality many_types many_key_paths async_long_O async_long_Onone deep_stack ring_O ring_Onone types_in_setup {enum_optionals,optionals_through}_{O,Onone} struct_results fork_run fork_exec spawn segments divert cxx sandbox float_literal dates async_values key_paths decode_optional missing_values machine features go_tasks go_stripped; do
    [[ $f == go_* && ! -f $f ]] && continue
    room; (prepare $f; touch $f.ready) &
done; wait
for f in *.embed; do [[ -f ${f%.embed}.ready ]] || { echo "FAIL  ${f%.embed} could not be prepared"; exit 1; }; done
cp "$kit"/bin/libhao*.dylib HaoRuntime/; ln -sfn "$guest/guest-root" HaoRuntime/guest-root; ln -sfn "$guest/converter" HaoRuntime/converter
mkdir -p tools/bin tools/share; echo data-ok > tools/share/d.txt; echo secret > secret.txt; mkdir -p own/bin; ln -s ../../tools/bin/tool own/bin/python; arm tools/bin/tool clang -O1 "$t/arm_tool.c"   # stays ARM-only

expect "generated code: rewritten, remapped, unmapped"    '^ALL OK' 30 ./j2
expect "generated code: rewriting while another thread runs it" ' 0 stale' 20 ./race
expect "generated code: space is reused in long sessions"  'round 399 .* bad 0' 60 ./churn
expect "generated code: rewritten at random, announced in every way" ' 0 stale' 20 ./announce 4
expect "generated code: reuse with threads and signals"    'bad 0$' 25 ./mt 5
expect "generated code: branches, loops, calls and flags between blocks" 'branches: [1-9][0-9]{3,} runs.* 0 wrong' 30 ./branches 3
expect "pairs of registers are written in whole halves"    'pairs: 5120000 read, .* 0 wrong' 30 ./pairs
# translated and worked out in C, one instruction after the other: the same
both() { local n=$1; shift; perl -e 'alarm 60; exec @ARGV' "$kit/bin/hao" "$@" > both.$1.a 2>/dev/null; HAO_INTERP=1 perl -e 'alarm 150; exec @ARGV' "$kit/bin/hao" "$@" > both.$1.b 2>/dev/null
    if [[ $(wc -c < both.$1.a) -ge 100 ]] && cmp -s both.$1.a both.$1.b; then echo "ok    $n"; else echo "FAIL  $n"; diff both.$1.a both.$1.b | head -5; fi; }
# A graphics processor that is not Apple's: libhao_metal.dylib must repair what macOS alone gets wrong on it (metal.m)
graphics() { local o; o=$(perl -e 'alarm 60; exec @ARGV' "$kit/bin/hao" ./metal.plain 2>&1)
    [[ "$o" == "no graphics processor" ]] && { echo "ok    graphics: none in this Mac"; return; }
    if [[ "$o" == $'0.75 1.25 0.339844 0\n0.75 1.25 0.350098 1\n0.75 1.25 0.359863 0\nchain 0: 0 wrong\nchain 1: 0 wrong\nchain 2: 0 wrong\nchain 3: 0 wrong\nbarrier 0: 0 wrong\nbarrier 1: 0 wrong' ]]
    then echo "ok    graphics: shaders that read their target; the order of concurrent encoders and dispatches"; else echo "FAIL  graphics"; head -8 <<<"$o"; fi; }
later both "fused multiply-add and conversions in every rounding mode" floats.plain
later both "floating point comparisons and their branches"  fcmp.plain
later both "random floating point programs"                 fpmix.plain 3000 $RANDOM
later both "SHA, ordered loads, flags"                      plain_ops.plain
later both "vector instructions, every form"                vectors.plain
later both "floating point: every form, mode and odd number"  fpmodes_noisy.plain
later both "the same in a program that never reads the flags" fpmodes_quiet.plain
later graphics
for k in 1 $((RANDOM + 2)); do expect "graphics: copies in the card's memory, random programs ($k)" '^seed .* results compared, 0 wrong|^no separate graphics card' 90 "$kit/bin/hao" ./metal_copies.plain $k 3000; done
for f in chains_*.plain; do later both "random chains on the same vector registers (${f//[!0-9]/})" $f; done
expect "a signal handler changes a vector register"        '^signal vectors ok 1500' 40 ./signal_vectors
expect "a signed library loads"                            '^taken 1 of 1' 20 ./damaged ./libwhole.dylib
one_bit() { local f taken="" said=0; for f in bad_*.dylib; do perl -e 'alarm 20; exec @ARGV' ./damaged ./$f > $f.out 2>&1; grep -q '^taken 1' $f.out && taken+=" $f"; grep -q 'does not match its hash' $f.out && said=$((said+1)); done
    [[ -z "$taken" && $said == 16 ]] && echo "ok    a library with one changed bit does not (16 places)" || echo "FAIL  damaged libraries: loaded:$taken; refused for the right reason: $said of 16"; grep -L "does not match its hash" bad_*.out | while read -r f; do echo "$f: $(tail -2 $f | cut -c1-300)"; done; }
later one_bit
expect "a library without a list of its functions"         '^no_table ok' 40 ./no_table
expect "blocks translated ahead, and damaged lists of them" '^ahead ok' 200 "$t/ahead.sh" "$kit/bin/hao"
expect "system libraries: addresses and names as dyld answers" 'wrong; [0-9]+ passed on, 0 wrong$' 60 ./sysimage
expect "messages, retain counts, exceptions, faults, swapped methods" '^messages: [1-9][0-9]{4,} checks, 0 wrong' 60 ./messages
expect "functions and blocks handed to macOS"              '^pointers: .* 0 wrong' 60 ./pointers ./data_lib.dylib ./code_lib.dylib
expect "images start on 16 KB pages"                       'aligned 0 0' 10 ./al
expect "lowest memory pages are reported as empty"          'lowest ok' 10 ./segments
expect "a program finds its own functions by name"          'names ok' 10 ./segments
expect "addresses between the parts of a program"           'gap ok 12' 10 ./segments
expect "a signal handler that diverts the program"          'divert ok' 40 ./divert
go_programs() {
    [[ -f go_tasks && -f go_stripped ]] || { echo "skip  Go programs (no Go compiler)"; return; }
    local n=0 k f; for k in 1 2 3 4 5 6 7 8; do for f in go_tasks go_stripped; do
        perl -e 'alarm 20; exec @ARGV' ./$f 2>/dev/null | grep -q '^go ok 16496 main.main true child <nil> arm64' && n=$((n+1)); done; done
    [[ $n == 16 ]] && echo "ok    Go programs: tasks, threads, traces, child programs" || echo "FAIL  Go programs: $n of 16 runs"
}
later go_programs
expect "app with its own memory allocator (1)"             'errors 0' 30 ./zone
expect "app with its own memory allocator (2)"             'errors 0' 30 ./zone2
expect "16 KB pages from every source, counts too"          'one page size everywhere' 30 ./page_size
expect "own memory allocator is called without faults"      'own table works, no faults' 30 ./zone_speed
ends_well() { perl -e 'alarm 20; exec @ARGV' ./$1 >/dev/null 2>&1 && echo "ok    $1" || echo "FAIL  $1"; }
later ends_well fork_run; later ends_well fork_exec
expect "an app with hundreds of Swift types"               '^types ok 400' 40 ./many_types
expect "Swift: an app with more than a thousand key paths"  '^all right' 40 ./many_key_paths
expect "each of them called without a detour"              ' unplaced=0 .* island_full=0' 40 "$kit/bin/hao" --stats ./many_key_paths_arm
expect "video encoders asked for a quality"                '^video quality ok' 40 ./video_quality
expect "C++ library, exceptions, threads"                  'cxx ok boom42' 15 ./cxx
expect "C++ file paths after entering a sandbox"           '"libthing.tar.gz" ".gz" .* parts 60 map 50 key number 9' 15 ./sandbox x "$guest"
expect "Swift number literals in generic code"             'raw Raw\(d: 27.5' 40 ./float_literal
expect "Swift Float16"                                     'all half values wrong: 0' 40 ./float_literal
same() { perl -e 'alarm 40; exec @ARGV' ./$2 > $2.arm 2>/dev/null; if [[ -s $2.native ]] && cmp -s $2.native $2.arm; then echo "ok    $1"; else echo "FAIL  $1"; diff $2.native $2.arm | head -5; fail=1; fi; }
later same "Swift dates (functions with more than 16 stack arguments)" dates
later same "Swift: the end of asynchronous sequences of optional objects" async_values
later same "Swift key paths" key_paths
later same "methods and blocks called by macOS with random arguments" callbacks_1
later same "the same (2)" callbacks_2
later same "Swift: absent values while decoding" decode_optional
likewise() { perl -e 'alarm 40; exec @ARGV' ./$2_$3 > $2_$3.arm 2>/dev/null; if [[ -s $2.native ]] && cmp -s $2.native $2_$3.arm; then echo "ok    $1"; else echo "FAIL  $1"; diff $2.native $2_$3.arm | head -5; fail=1; fi; }
later likewise "Swift: absent values of an app's own enum" enum_optionals O
later likewise "Swift: the same, unoptimised" enum_optionals Onone
later likewise "Swift: absent values through Combine, SwiftUI and tasks" optionals_through O
later likewise "Swift: the same, unoptimised (2)" optionals_through Onone
later likewise "Swift: long asynchronous loops that never wait" async_long O
later likewise "Swift: the same, unoptimised (3)" async_long Onone
expect "C functions that take or give structures"          '^struct results ok' 40 ./struct_results
ring() { [[ $(for k in 0 1 2 3 4; do perl -e 'alarm 40; exec @ARGV' ./$1 $k 2>/dev/null; done | grep -c 'ring ok .* 57$') == 5 ]] && echo "ok    $2" || echo "FAIL  $2"; }
later ring ring_O "Swift: lists of values that are optional twice"
later ring ring_Onone "Swift: such lists handled by macOS's own code"
expect "Swift: types that need each other while being set up"  '^types ok 22244400' 40 ./types_in_setup
# Each of the 260 shapes by itself
missing_values() {
    local bad; bad=$(seq 0 259 | xargs -P 4 -n 1 sh -c 'perl -e "alarm 20; exec @ARGV" ./missing_values $0 >/dev/null 2>&1 || echo $0')
    [[ -z "$bad" ]] && echo "ok    Swift: absent values of 260 shapes" || echo "FAIL  Swift: absent values, shapes" $bad
}
later missing_values
expect "the processor a converted program is told"         '^machine arm64 arm64 arm64 type 100000c 100000c arm64 1 translated 0$' 10 ./machine
expect "ARM-only tool started by a converted app"          'agent exit 5' 40 ./spawn "$w/tools/bin/tool"
wait
# a tool locked in by the app's own rules: it runs, with the ARM libraries, and may read or write nothing more than without us
for k in system bare; do
    expect "a tool the app locks in ($k rules)"            'parts 60 map 50 key number 9' 15 ./lockdown $k ./sandbox
    expect "an ARM-only tool locked in ($k rules)"         'sibling data-ok' 40 ./lockdown $k "$w/tools/bin/tool"
    expect "the lock still holds ($k rules)"               '^r-r------- looked' 15 ./lockdown $k ./lockdown look "$w/tools/share/d.txt" "$w/HaoRuntime/libhao.dylib" "$w/secret.txt" "$guest/crashes.log" "$HOME/.zshrc"
done
expect "ARM features it is told about work"                '^features 30 wrong 0$' 20 ./features
# In a home folder of its own, with this build's shells: a script, and env in a script, that start the ARM-only tool
h="$w/home/Library/Application Support/Intel-Hao-Xcode27"; mkdir -p "$h/converter.d"; ln -s "$guest/guest-root" "$h/guest-root"
cp "$root"/converter/*.sh "$h/converter.d/"; ln -s "$kit" "$h/converter.d/kit"; ln -s "$h/converter.d" "$h/converter"
HOME="$w/home" /bin/bash "$root/converter/update-tools.sh" "$kit/bin" || { echo "FAIL  shells"; fail=1; }
printf '#!/bin/sh\nexec "%s" "$@"\n' "$w/tools/bin/tool" > tools/bin/by_sh; printf '#!/usr/bin/env zsh\n"%s" "$@"\n' "$w/tools/bin/by_sh" > tools/bin/by_env; chmod 755 tools/bin/by_*
rm HaoRuntime/converter; ln -s "$h/converter" HaoRuntime/converter
stack_note() { env HOME="$w/home" perl -e 'alarm 40; exec @ARGV' ./deep_stack >/dev/null 2>&1
    grep -q 'deep_stack.*stack nearly used up' "$h/crashes.log" && echo "ok    a thread that runs out of stack leaves a note" || echo "FAIL  no note about a full stack"; }
later stack_note
expect "ARM-only tool started by a shell script"           'agent exit 5' 40 env HOME="$w/home" ./spawn "$w/tools/bin/by_sh"
o="$w/own/bin/python"
expect "a tool hears by which link and name it was started" "^started as $o, executable_path=$o\$" 40 env HOME="$w/home" PATH="$w/own/bin:$PATH" ./spawn python where
printf '#!/bin/sh\nexec python where\n' > tools/bin/by_name; chmod 755 tools/bin/by_name
expect "a shell script starts it by its bare name"         "^started as $o, executable_path=$o\$" 40 env HOME="$w/home" PATH="$w/own/bin:$PATH" ./spawn "$w/tools/bin/by_name"
expect "the same through env, zsh and another script"      'agent exit 5' 40 env HOME="$w/home" ./spawn "$w/tools/bin/by_env"
wait; cat result.*; grep -q '^FAIL' result.* && fail=1
key=$(grep -l "^$(cd "$w" && pwd -P)/" "$guest"/arm-programs/*/source 2>/dev/null); [[ -n "$key" ]] && rm -rf "$(dirname "${key:?}")"
exit $fail
