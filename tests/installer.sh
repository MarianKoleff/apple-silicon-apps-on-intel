#!/bin/bash
# The installer without its window, in an empty home folder, with tests/fake-ipsw.sh for the download.
# Needs dist/ (scripts/build.sh) and the ARM libraries on this Mac. Nothing is downloaded; about 40 seconds.
# Usage: tests/installer.sh [window]    "window" opens the real window on such a home folder, with a slower copy
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
real="$HOME/Library/Application Support/Intel-Hao-Xcode27/guest-root/System/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e"
export FAKE_FROM; FAKE_FROM=$(dirname "$(readlink "$real")")
[[ -f "$FAKE_FROM/dyld_shared_cache_arm64e" ]] || { echo "The ARM libraries are not on this Mac." >&2; exit 1; }
w=$(mktemp -d); w=$(cd "$w" && pwd -P); trap 'rm -rf "${w:?}"' EXIT
app="$w/Install Apple Silicon Apps on Intel Mac.app"; mkdir "$w/home"
ditto --clone "$root/dist/$(basename "$app")" "$app"
p="$app/Contents/Resources/payload"
mv "$p/tools/ipsw" "$w/ipsw"; export FAKE_REAL="$w/ipsw"
install -m 755 "$root/tests/fake-ipsw.sh" "$p/tools/ipsw"
/usr/bin/plutil -replace ipsw.executable_sha256 -string "$(shasum -a 256 "$p/tools/ipsw" | awk '{print $1}')" "$p/releases/tools-lock.json"
# validate-guest-cache.sh checks the helper with the same checksum
/usr/bin/xattr -rw com.apple.quarantine "0083;00000000;Browser;00000000-0000-0000-0000-000000000000" "$app"      # as in an image from the internet
export HOME="$w/home" INTEL_HAO_PLACES="$w/home/Applications:$w/Utilities"; sup="$HOME/Library/Application Support/Intel-Hao-Xcode27"
if [[ "${1:-}" == window ]]; then
    codesign --force --deep --sign - "$app" 2>/dev/null
    FAKE_SLOW=1 "$app/Contents/MacOS/Installer"; exit
fi
fail=0
check() { if grep -qE -- "$2" <<<"$3"; then echo "ok    $1"; else echo "FAIL  $1"; tail -5 <<<"$3"; fail=1; fi; }
none() { if [[ -z "$2" ]]; then echo "ok    $1"; else echo "FAIL  $1: $2"; fail=1; fi; }
r=$(bash "$p/install.sh" --check 2>&1)
check "looks: nothing there yet"          '^@C libraries no' "$r"
check "looks: no converter yet"           '^@C converter no' "$r"
none  "looking changes nothing"           "$(ls -A "$HOME")"
r=$(FAKE_FAIL=1 bash "$p/install.sh" 2>&1)
check "lost connection is reported"       '^FAILED: The ARM system libraries could not be downloaded' "$r"
bash "$p/install.sh" > "$w/log" 2>&1 & pid=$!
for _ in {1..150}; do [[ $(grep -c '^@B' "$w/log") -ge 2 ]] && break; sleep 0.1; done
kill -TERM "$pid"; wait "$pid"; sleep 0.5
check "stopping: finished files are used again" 'keeping dyld_shared_cache_arm64e' "$(cat "$w/log")"
none  "stopping: nothing runs on"         "$(pgrep -f "$p/"; pgrep -f "$sup/")"
none  "stopping: no lock is left"         "$(ls -d "$sup"/guest-cache/.fetch-*.lock 2>/dev/null)"
mkdir "$sup/guest-cache/.fetch-25G83-Mac14,8.lock"      # as after a power cut
r=$(bash "$p/install.sh" 2>&1)
check "installs"                          '^DONE: Ready' "$r"
check "shows progress"                    '^@B [0-9]+ 5824684092$' "$r"
for n in 1 2 3 4; do check "part $n is finished"  "^@D $n " "$r"; done
none  "nothing installed has the mark of a download" "$(xattr -r "$sup" "$HOME/Applications" 2>/dev/null | grep com.apple.quarantine | head -3)"
check "the converter is there"            '^[0-9.]+$' "$(plutil -extract CFBundleShortVersionString raw "$HOME/Applications/Apple Silicon App Converter.app/Contents/Info.plist")"
none  "no unfinished files are left"      "$(find "$sup" -name '.ipsw-*' -o -name 'selftest.*' -o -name .interrupted-partials -o -name .fetch-result)"
m="$w/Utilities/Apple Silicon App Converter.app"; mkdir "$w/Utilities"; mv "$HOME/Applications/$(basename "$m")" "$m"
check "a moved converter: apps still reach its parts" 'keep-copy' "$(ls "$sup/converter/")"
plutil -replace CFBundleShortVersionString -string 0.1 "$m/Contents/Info.plist"; chmod 555 "$w/Utilities"
r=$(bash "$p/install.sh" 2>&1); chmod 755 "$w/Utilities"
check "a moved converter is renewed where it is" "^$(cat "$root/VERSION")\$" "$(plutil -extract CFBundleShortVersionString raw "$m/Contents/Info.plist")"
check "its signature is in order"         '^valid$' "$(codesign --verify --deep --strict "$m" 2>&1 && echo valid)"
none  "no second converter appears"       "$(ls "$HOME/Applications")"
# any folder and any name: the app notes its place when it is opened
o="$w/Můj výběr/Tools & more"; mkdir -p "$o"; mv "$m" "$o/Převodník.app"; o="$o/Převodník.app"
"$o/Contents/MacOS/$(plutil -extract CFBundleExecutable raw "$o/Contents/Info.plist")" >/dev/null 2>&1 & pid=$!
for _ in {1..100}; do grep -q "výběr" "$sup/converter-app" 2>/dev/null && break; sleep 0.1; done; kill "$pid"; wait "$pid" 2>/dev/null
check "opened elsewhere under another name: found" "^@C at .*/Tools & more/.*\.app\$" "$(bash "$p/install.sh" --check 2>&1)"
plutil -replace CFBundleShortVersionString -string 0.1 "$o/Contents/Info.plist"
r=$(bash "$p/install.sh" 2>&1)
check "and renewed there"                 "^$(cat "$root/VERSION")\$" "$(plutil -extract CFBundleShortVersionString raw "$o/Contents/Info.plist")"
none  "still no second converter"         "$(ls "$HOME/Applications" | cat; ls "$w/Utilities")"
check "again: libraries are not downloaded" '^@D 3 Already there' "$r"
check "again: done"                       '^DONE: Ready' "$r"
mv "$p/selftest/HelloArm.app/Contents/Info.plist" "$w/"; r=$(bash "$p/install.sh" 2>&1); mv "$w/Info.plist" "$p/selftest/HelloArm.app/Contents/"
check "a failed test is a failure"        '^FAILED: ' "$r"
none  "a failed test is no success"       "$(grep '^DONE' <<<"$r")"
exit $fail
