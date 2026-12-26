#!/bin/bash
# Hao: make a prepared copy of one Apple-silicon-only program that a converted
# app wants to start (a tool the app downloaded, for example). The runtime runs
# this the first time and starts the copy instead. The original is only read.
#
# Usage: prepare-program.sh /real/path/of/program /cache/dir/for/it
# Result: <cache dir>/program, a link to the prepared copy (made last).
set -uo pipefail
src="${1:-}"; dst="${2:-}"
here="$(cd "$(dirname "$0")" && pwd -P)"
kit="$here/kit"
clt=/Library/Developer/CommandLineTools
python="$clt/usr/bin/python3"
host_cache=/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld
base="$HOME/Library/Application Support/Intel-Hao-Xcode27"
store="$base/arm-programs"
umask 077
mkdir -p "$store" || exit 1
exec >>"$store/log.txt" 2>&1 </dev/null
export TMPDIR="$store/.tmp"; mkdir -p "$TMPDIR"
say() { printf '%s %s\n' "$(date '+%F %T')" "$*"; }
[[ -f "$src" && "$dst" == "$store/"?* && "$dst" != *..* ]] || { say "bad arguments: $src -> $dst"; exit 1; }
[[ -x "$python" && -f "$kit/tools/hao-embed" ]] || { say "converter parts missing: $kit"; exit 1; }

# A failure is remembered for ten minutes (the folder name changes with the file).
[[ -n "$(/usr/bin/find "$dst.failed" -mmin -10 2>/dev/null)" ]] && exit 1

# One preparation at a time for one program; others wait for its result.
lock="$dst.lock"
if ! mkdir "$lock" 2>/dev/null; then
    for _ in $(seq 240); do
        [[ -L "$dst/program" ]] && exit 0
        [[ -d "$lock" ]] || exit 1          # the other attempt ended without a copy
        owner=$(cat "$lock/pid" 2>/dev/null)
        [[ -n "$owner" ]] && ! kill -0 "$owner" 2>/dev/null && break
        sleep 0.5
    done
    [[ -L "$dst/program" ]] && exit 0
    rm -rf "$lock"; mkdir "$lock" 2>/dev/null || exit 1
fi
echo $$ > "$lock/pid"
trap 'rm -rf "$lock"' EXIT
[[ -L "$dst/program" ]] && exit 0
fail() { say "not prepared: $src: $*"; rm -rf "$dst"; : > "$dst.failed"; exit 1; }
say "preparing $src"
rm -rf "$dst"

# A file macOS still marks as downloaded has not been approved by the user.
/usr/bin/xattr -p com.apple.quarantine "$src" >/dev/null 2>&1 && fail "still quarantined by macOS"

# The copy sits in a mirror of the last three folders, with links to everything
# beside it, so that paths relative to the program (../lib, a sibling) work.
name=$(basename "$src"); dir=$(dirname "$src")
levels=(); at="$dir"
for _ in 1 2 3; do
    case "$at" in /|/usr|/opt|/Users|/private|/private/tmp|/private/var|/Applications|/Library|"$HOME"|"$HOME/Library"|"$HOME/Applications"|"$HOME/Library/Application Support") break ;; esac
    levels=("$at" ${levels[@]+"${levels[@]}"}); at=$(dirname "$at")
done
place="$dst/root"; mkdir -p "$place" || fail "no cache folder"
shopt -s nullglob dotglob
for ((i = 0; i < ${#levels[@]}; i++)); do
    place="$place/$(basename "${levels[i]}")"; mkdir -p "$place" || fail "no cache folder"
    skip="$name"; ((i + 1 < ${#levels[@]})) && skip=$(basename "${levels[i+1]}")
    n=0
    for e in "${levels[i]}"/*; do
        b=$(basename "$e")
        [[ "$b" == "$skip" || "$b" == HaoRuntime ]] && continue
        ((++n > 500)) && break
        ln -s "$e" "$place/$b"
    done
done
target="$place/$name"
cp -c "$src" "$target" 2>/dev/null || cp "$src" "$target" || fail "copy failed"
# An Apple silicon Mac runs only programs whose signature is intact: the copy is checked, then changed.
/usr/bin/codesign --verify --strict "$target" || fail "its signature is not valid"
chmod u+rwx "$target"
export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"
"$python" "$kit/tools/hao-embed" --in-place --public-entitlements-only --sandbox-exceptions --x86-cache "$host_cache" \
    --stub "$kit/bin/hao-stub" --bundle-runtime HaoRuntime "$target" || fail "hao-embed failed"
/usr/bin/lipo -archs "$target" 2>/dev/null | grep -qw x86_64 || fail "no Intel part was added"
for lib in libhao.dylib libhao_identity.dylib libhao_swift_compat.dylib libhao_metal.dylib; do
    [[ -f "$place/HaoRuntime/$lib" || ! -f "$kit/bin/$lib" ]] || cp "$kit/bin/$lib" "$place/HaoRuntime/"
done
link="$HOME/Library/Application Support/Intel-Hao-Xcode27/converter"   # see prepare-app.sh
[[ -e "$link" ]] || /bin/bash "$here/keep-copy.sh"
ln -sfn "$link" "$place/HaoRuntime/converter"
[[ -d "$base/guest-root/System" ]] && ln -sfn "$base/guest-root" "$place/HaoRuntime/guest-root"
printf '%s' "$src" > "$dst/source"
ln -s "$target" "$dst/program" || fail "cannot finish"

# Copies made for earlier versions of the same file, unless one is running.
for old in "$store"/*/source; do
    o=$(dirname "$old")
    [[ "$o" == "$dst" || "$(cat "$old")" != "$src" ]] && continue
    /usr/bin/pgrep -qf "$o/" || rm -rf "$o"
done
rm -f "$dst.failed"
say "ready: $target"
