#!/bin/bash
# Apple Silicon App Converter: make a prepared copy of an Apple-silicon-only Mac app that
# starts on this Intel Mac through the Hao runtime. The original app is only read.
#
# Usage: prepare-app.sh [--progress] [--out FOLDER] /path/to/Some.app (or a .zip, .dmg, .tar.gz ... with one app in it)
#   Saves to /Applications, or to the Desktop where that is not allowed; --out names another folder.
#   The name stays the same unless another app has it already: then it is "Some (converted).app".
#   An earlier converted copy is replaced (and kept, see REPLACED).
# Lines for the window app (converter/ConverterApp.swift):
#   @P FRACTION TEXT   progress, with --progress only
#   @N NAME            the app found in a .zip or .dmg, with --progress only
#   NATIVE: / ALREADY: nothing to do, the app runs on this Mac / was converted before
#   REPLACED: PATH     where the earlier converted copy was put
#   WARNING: TEXT      parts of the app will not work
#   DONE: PATH         the converted app
#   FAILED: TEXT       nothing was changed
set -uo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
kit="$here/kit"                      # hao-embed tools, hao-stub, front/stub.o, runtime libraries
embed="$kit/tools/hao-embed"
stub="$kit/bin/hao-stub"
python=/Library/Developer/CommandLineTools/usr/bin/python3
clt=/Library/Developer/CommandLineTools
host_cache=/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld
support="$HOME/Library/Application Support/Intel-Hao-Xcode27"
guest_root="$support/guest-root"

say() { printf '%s\n' "$*"; }
die() { say "FAILED: $*"; exit 1; }
show=0; out=""
progress() { [[ $show == 1 ]] && printf '@P %s %s\n' "$1" "$2"; return 0; }
part() { /usr/bin/awk -v a="$1" -v b="$2" -v n="$3" -v m="$4" 'BEGIN { x = m > 0 ? n / m : 1; if (x > 1) x = 1; printf "%.3f", a + (b - a) * x }'; }

while [[ "${1:-}" == --* ]]; do
    case "$1" in
        --progress) show=1; shift ;;
        --out) out="${2:-}"; [[ -d "$out" ]] || die "The folder does not exist: $out"; shift 2 ;;
        *) die "Unknown option: $1" ;;
    esac
done

# --- everything is made in a folder of our own and moved into place when it is finished
mkdir -p "$support" || die "Cannot create a folder in your Library folder."
for w in "$support"/work.*; do
    [[ -d "$w" ]] && ! kill -0 "${w##*.}" 2>/dev/null || continue
    [[ -d "$w/disk" ]] && /usr/bin/hdiutil detach -quiet -force "$w/disk" 2>/dev/null
    rm -rf "$w"
done
work="$support/work.$$"
child=""; disk=""
cleanup() {
    [[ -n "$child" ]] && kill "$child" 2>/dev/null
    [[ -n "$disk" ]] && { /usr/bin/hdiutil detach -quiet "$disk" 2>/dev/null || /usr/bin/hdiutil detach -quiet -force "$disk" 2>/dev/null; }
    rm -rf "${work:?}"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
mkdir -p "$work" || die "Cannot create a folder in your Library folder."

progress 0 "Checking the app"
app="${1:-}"
app="${app%/}"

# --- a downloaded file with the app in it
downloaded=0                         # macOS marks it as downloaded: Gatekeeper must accept the app
unpack() { "$@" </dev/null >"$work/unpack.log" 2>&1 & child=$!; wait "$child"; local r=$?; child=""; return $r; }
lower=$(printf '%s' "$app" | /usr/bin/tr '[:upper:]' '[:lower:]')
if [[ -f "$app" ]]; then
    progress 0.005 "Opening $(basename "$app")"
    /usr/bin/xattr -p com.apple.quarantine "$app" >/dev/null 2>&1 && downloaded=1
    size=$(/usr/bin/stat -f %z "$app"); free=$(/bin/df -k "$support" | /usr/bin/awk 'NR==2 {print $4}')
    [[ "${free:-0}" -gt $((size / 1024 * 6 + 500000)) ]] || die "Not enough free disk space to unpack $(basename "$app")."
    from="$work/unpacked"; mkdir -p "$from"
    case "$lower" in
        *.zip) unpack /usr/bin/ditto -x -k "$app" "$from" || die "The file could not be unpacked. Download it again." ;;
        *.tar.gz|*.tgz|*.tar.xz|*.tar.bz2|*.tbz) unpack /usr/bin/tar -xf "$app" -C "$from" || die "The file could not be unpacked. Download it again." ;;
        *.dmg) disk="$work/disk"; mkdir "$disk"
            unpack /usr/bin/hdiutil attach -nobrowse -readonly -noautoopen -mountpoint "$disk" "$app" || { disk=""; die "The disk image could not be opened. Open it in Finder and drag the app here."; }
            from="$disk" ;;
        *) die "This is neither a Mac app nor a .zip or .dmg file with one in it." ;;
    esac
    found=()
    while IFS= read -r -d '' f; do found+=("$f"); done < <(/usr/bin/find "$from" -maxdepth 3 -name __MACOSX -prune -o -type d -name '*.app' -prune -print0 2>/dev/null)
    [[ ${#found[@]} -eq 1 ]] || die "There are ${#found[@]} apps in $(basename "$app"), not one. Open it in Finder and drag the app here."
    app="${found[0]}"
    [[ $show == 1 ]] && printf '@N %s\n' "$(basename "$app" .app)"
fi
[[ -n "$app" && -d "$app" && "$app" == *.app ]] || die "Give one .app bundle."
app="$(cd "$app" && pwd -P)"
[[ -x "$python" && -x "$clt/usr/bin/clang" ]] || die "Apple's Command Line Tools are missing. Run 'Install Apple Silicon Apps on Intel Mac' first."
[[ -f "$embed" && -f "$stub" && -f "$kit/bin/libhao.dylib" ]] || die "The converter's runtime kit is incomplete: $kit"
[[ -f "$host_cache/dyld_shared_cache_x86_64h" ]] || die "This Mac's Intel system cache was not found."

plist="$app/Contents/Info.plist"
[[ -f "$plist" ]] || die "This is not a Mac app (it has no Contents/Info.plist)."
exe_name=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist" 2>/dev/null) || die "The app names no main executable."
main="$app/Contents/MacOS/$exe_name"
[[ -f "$main" ]] || die "The app's main program is missing: $main"
is_converted() { [[ -f "$1/Contents/MacOS/HaoRuntime/libhao.dylib" && -L "$1/Contents/MacOS/HaoRuntime/converter" ]]; }
archs=$(/usr/bin/lipo -archs "$main" 2>/dev/null) || die "The app's main program is not a Mac program."
if is_converted "$app"; then say "ALREADY: This app was already converted. Open it as it is."; exit 0; fi
case " $archs " in
    *" x86_64 "*) say "NATIVE: This app already has an Intel version and runs on this Mac as it is."; exit 0 ;;
esac
case " $archs " in
    *" arm64 "*|*" arm64e "*) ;;
    *) die "The app has no Apple silicon code (found: $archs)." ;;
esac

# Gatekeeper: a downloaded app is converted only if macOS itself accepts the
# original (notarized, App Store or otherwise approved). The copy is modified,
# so macOS could not assess it afterwards.
if [[ $downloaded == 1 ]] || /usr/bin/xattr -p com.apple.quarantine "$app" >/dev/null 2>&1; then
    progress 0.01 "Asking macOS whether the original is safe"
    if ! assessment=$(/usr/sbin/spctl --assess --type execute -v "$app" 2>&1); then
        say "$assessment"
        die "macOS does not accept the original app (Gatekeeper), so it was not converted."
    fi
    say "Gatekeeper accepts the original: $(printf '%s' "$assessment" | /usr/bin/tail -n 2 | /usr/bin/tr '\n' ' ')"
fi

# --- where it goes
can_write() { local t; t=$(/usr/bin/mktemp -d "$1/.asac.XXXXXX" 2>/dev/null) && rmdir "$t"; }
running() { /bin/ps -axo comm= | /usr/bin/grep -F "$1/Contents/" >/dev/null; }
name=$(basename "$app" .app)
choose() { # FOLDER: sets target; fails when an app that would be replaced is open
    local n
    for n in "$name" "$name (converted)"; do
        target="$1/$n.app"
        [[ -e "$target" || -L "$target" ]] || return 0
        [[ "$target" -ef "$app" ]] && continue
        is_converted "$target" || continue
        running "$target" && die "The earlier converted copy is open. Quit $name, then convert it again."
        return 0
    done
    die "There are already two other apps called $name in $1."
}
if [[ -z "$out" ]]; then out=/Applications; can_write "$out" || out="$HOME/Desktop"; fi
choose "$out"

inner="$work/$name.app"

say "Copying $name ..."
total=$(/usr/bin/du -sk "$app" 2>/dev/null | /usr/bin/awk '{print $1}')
free=$(/bin/df -k "$support" | /usr/bin/awk 'NR==2 {print $4}')
[[ "${free:-0}" -gt $((${total:-0} + 500000)) ]] || die "Not enough free disk space for a copy of $name."
progress 0.02 "Copying $name"
/usr/bin/ditto --clone "$app" "$inner" & child=$!
while kill -0 "$child" 2>/dev/null; do
    sleep 0.5
    [[ $show == 1 ]] && progress "$(part 0.02 0.35 "$(/usr/bin/du -sk "$inner" 2>/dev/null | /usr/bin/awk '{print $1+0}')" "$total")" "Copying $name"
done
wait "$child" || die "The app could not be copied."
child=""
/usr/bin/xattr -dr com.apple.quarantine "$inner" 2>/dev/null

runtime="$inner/Contents/MacOS/HaoRuntime"
mkdir -p "$runtime" && cp "$kit/bin/libhao.dylib" "$kit/bin/libhao_identity.dylib" "$runtime/" || die "The translator could not be added to the app."
for f in libhao_swift_compat.dylib libhao_metal.dylib; do [[ -f "$kit/bin/$f" ]] && cp "$kit/bin/$f" "$runtime/"; done
# What the runtime looks up beside itself: the downloaded ARM system libraries
# (needed by many C++ apps) and this converter, whose prepare-program.sh makes
# Apple-silicon-only tools that the app brings or downloads later startable.
ln -sfn "$guest_root" "$runtime/guest-root"
# They use a copy of its working parts in the Library, so that the converter can be moved, renamed or deleted.
if [[ "$here" == *.app/Contents/Resources || ! -e "$support/converter/prepare-program.sh" ]]; then
    /bin/bash "$here/keep-copy.sh" || die "The converter's parts could not be copied to your Library folder."
fi
ln -sfn "$support/converter" "$runtime/converter"

export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"

# Every Apple-silicon-only program in the bundle gets Hao's Intel stub; ARM
# libraries and frameworks stay as they are (Hao loads them as ARM code).
is_arm_program() {
    local f=$1 a
    a=$(/usr/bin/lipo -archs "$f" 2>/dev/null) || return 1
    case " $a " in *" x86_64 "*) return 1 ;; esac
    case " $a " in *" arm64 "*|*" arm64e "*) ;; *) return 1 ;; esac
    # Not otool: it reads "Helper (GPU)" as an archive member name and fails.
    /usr/bin/file -b "$f" 2>/dev/null | /usr/bin/grep -q 'Mach-O 64-bit executable'
}
embed_one() { # FILE: in the background, so that a cancelled conversion stops at once
    local target=$1 rel
    rel=$("$python" -I -c 'import os,sys; print(os.path.relpath(sys.argv[1], os.path.dirname(sys.argv[2])))' "$runtime" "$target")
    "$python" "$embed" --in-place --public-entitlements-only --sandbox-exceptions --x86-cache "$host_cache" \
        --stub "$stub" --bundle-runtime "$rel" "$target" > "$work/embed.log" 2>&1 </dev/null & child=$!
    wait "$child"; local r=$?; child=""
    [[ $r == 0 ]] && /usr/bin/lipo -archs "$target" 2>/dev/null | /usr/bin/grep -qw x86_64
}

# Programs begin with one of these numbers. Some apps mark all their files as executable, over a thousand texts and pictures: starting lipo
# for each took from a quarter of a minute to minutes, and the window stood still. The first four bytes are read here, all in one go.
maybe_programs() {
    /usr/bin/find "$inner" -type f -perm +111 -print0 | "$python" -I -c '
import sys
for name in sys.stdin.buffer.read().split(b"\0"):
    try:
        with open(name, "rb") as f: magic = f.read(4)
    except OSError: continue
    if magic in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"): sys.stdout.buffer.write(name + b"\0")'
}
progress 0.36 "Looking for the programs in $name"
inner_main="$inner/Contents/MacOS/$exe_name"
programs=("$inner_main")
while IFS= read -r -d '' f; do
    [[ "$f" == "$inner_main" || "$f" == "$runtime/"* ]] && continue
    is_arm_program "$f" && programs+=("$f")
done < <(maybe_programs)

# The bar follows the size of the programs, not their number: one of 350 MB takes longer than ten small ones.
bytes() { /usr/bin/stat -f %z "$@" 2>/dev/null | /usr/bin/awk '{ s += $1 } END { printf "%.0f", s }'; }
all=$(bytes "${programs[@]}"); past=0
ok=0; failed=0; n=0
for f in "${programs[@]}"; do
    progress "$(part 0.37 0.97 "$past" "$all")" "Preparing program $((n + 1)) of ${#programs[@]}: $(basename "$f")"
    n=$((n + 1)); past=$((past + $(bytes "$f")))
    if embed_one "$f"; then ok=$((ok + 1)); continue; fi
    /usr/bin/tail -n 5 "$work/embed.log"
    if [[ "$f" == "$inner_main" ]]; then
        /usr/bin/grep -qE "signature|does not match" "$work/embed.log" &&
            die "The app was changed or damaged after its maker signed it. Get a fresh copy and try again."
        die "The app's main program could not be prepared."
    fi
    failed=$((failed + 1)); say "  still Apple-silicon-only: ${f#"$inner/"}"
done
say "Programs prepared: $ok, not prepared: $failed"
# LaunchServices sets the translator's switch itself, so that the process is not restarted (see launch-info.py)
"$python" -I "$here/launch-info.py" "$kit/tools" "$inner" || say "WARNING: The app's menu bar icon, if it has one, will not appear."
# macOS counts the app's helper programs to the app again (permissions, see seal.py)
"$python" -I "$here/seal.py" "$kit/tools" "$inner" || say "WARNING: Helper programs of the app may not get the permissions you give the app."

# An updater that would replace the converted app gets the new version for the Downloads folder instead
/bin/bash "$here/guard-updates.sh" "$kit" "$inner" || say "WARNING: The app's own updater may replace the converted app with one that does not start on this Mac. Turn automatic updates off in it."

# tools prepared earlier for converted apps get this translator too
/bin/bash "$here/update-tools.sh" "$kit/bin" || say "Some tools of converted apps keep an older translator."

# --- into place
progress 0.98 "Saving"
choose "$out"                        # again: the folder may have changed meanwhile
place() { # moves the finished copy to $target; an earlier converted copy is kept in replaced/
    local old=""
    if [[ -e "$target" ]]; then
        old="$support/replaced/$(basename "$target" .app) $(date +%Y-%m-%d\ %H.%M.%S).app"
        mkdir -p "$support/replaced" && mv "$target" "$old" 2>/dev/null || return 1
    fi
    if mv "$inner" "$target" 2>/dev/null; then [[ -n "$old" ]] && say "REPLACED: $old"; return 0; fi
    [[ -n "$old" ]] && mv "$old" "$target"
    return 1
}
if ! place; then
    [[ "$out" == /Applications ]] || die "The converted app could not be saved in $out."
    say "macOS did not allow a change in the Applications folder; saving on the Desktop."
    out="$HOME/Desktop"; choose "$out"; place || die "The converted app could not be saved on the Desktop."
fi
/usr/bin/touch "$target"             # Finder reads its icon again
[[ $failed -eq 0 ]] || say "WARNING: $failed of the app's smaller programs cannot start on this Mac; parts of the app may not work."
progress 1 "Done"
say "DONE: $target"
