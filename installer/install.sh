#!/bin/bash
# Apple Silicon Apps installer: sets up everything needed to convert and run
# Apple-silicon-only Mac apps on an Intel Mac with the Hao runtime.
#
# Installs for the current user only; no administrator rights are used.
# Apple's own pieces are not packaged: the Command Line Tools install is
# triggered through macOS, and the ARM system libraries are downloaded from
# Apple by the pinned ipsw helper.
#
# Usage: install.sh [--check]     --check only looks: what is there, what is missing
# Lines for the window app (installer/InstallerApp.swift):
#   @C NAME VALUE        with --check: tools yes|no, libraries yes|no, converter VERSION|no, free GB
#   @C at PATH           where the converter is, also after part 2
#   @S N TEXT            part N starts, or what it is doing now (1 tools, 2 converter, 3 libraries, 4 test)
#   @B DONE TOTAL        bytes of part 3
#   @D N TEXT            part N is finished
#   DONE: / FAILED: TEXT the end
set -uo pipefail

payload="$(cd "$(dirname "$0")" && pwd)"
check=0; [[ "${1:-}" == --check ]] && check=1
home=${HOME:?HOME is not set}
support="$home/Library/Application Support/Intel-Hao-Xcode27"
apps="$home/Applications"
converter="$apps/Apple Silicon App Converter.app"      # or where an earlier one is, in any folder
at=$(/bin/bash "$payload/where.sh"); [[ -n "$at" ]] && converter="$at"
clt=/Library/Developer/CommandLineTools
libraries_bytes=5824684092           # the ARM system libraries pinned in releases/prebuilt-tahoe.json

# A part of this installer, without the mark of a download that the image had (ditto --noqtn alone keeps it on macOS 26).
own_copy() { /usr/bin/ditto --noqtn "$1" "$2" && { /usr/bin/xattr -dr com.apple.quarantine "$2" 2>/dev/null; ! /usr/bin/xattr -r "$2" 2>/dev/null | /usr/bin/grep -q com.apple.quarantine; }; }
step() { printf '@S %s %s\n' "$1" "$2"; }
part_done() { printf '@D %s %s\n' "$1" "$2"; }
finish() { # CODE TEXT
    if [[ $1 == 0 ]]; then printf 'DONE: %s\n' "$2"; else printf 'FAILED: %s\n' "$2"; fi
    exit "$1"
}
# Long commands run in the background with wait, so that Cancel stops at once, with everything they started.
child=""; try=""; helper=""
kill_tree() { local c; for c in $(/usr/bin/pgrep -P "$1"); do kill_tree "$c"; done; kill "$1" 2>/dev/null; }
trap '[[ -n "$child" ]] && kill_tree "$child"; [[ -n "$try" ]] && rm -rf "${try:?}"; [[ -n "$helper" ]] && rm -f "$helper"' EXIT
trap 'exit 130' INT TERM HUP

# ---------------------------------------------------------------- checks
[[ "$(/usr/bin/uname -m)" == x86_64 && "$(/usr/sbin/sysctl -n sysctl.proc_translated 2>/dev/null || echo 0)" != 1 ]] ||
    finish 64 "This installer is for Intel Macs. Apple silicon Macs run these apps already."
os_version=$(/usr/bin/sw_vers -productVersion); os_build=$(/usr/bin/sw_vers -buildVersion)
echo "macOS $os_version ($os_build), Intel"
case "$os_version" in
    26.*) ;;
    *) echo "WARNING: the bundled Hao runtime was built and tried on macOS 26 (Tahoe). On macOS $os_version it may not work." ;;
esac
[[ -f /System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_x86_64h ]] ||
    finish 69 "This Mac's Intel system library cache was not found where macOS 26 keeps it."
have_cache=NO
[[ -e "$support/guest-root/System/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e" ]] && have_cache=YES
free_gb=$(/bin/df -g "$home" | /usr/bin/awk 'NR==2 {print $4}')
if [[ "$have_cache" == NO && "${free_gb:-0}" -lt 8 ]]; then
    finish 69 "Not enough free disk space: about 8 GB are needed for Apple's ARM system libraries, $free_gb GB are free."
fi
for f in kit/tools/hao-embed kit/bin/hao-stub kit/bin/libhao.dylib kit/bin/front/stub.o prepare-app.sh prepare-program.sh launch-info.py seal.py guard-updates.sh keep-copy.sh where.sh update-tools.sh \
         scripts/fetch-guest-cache.sh tools/ipsw releases/prebuilt-tahoe.json "Apple Silicon App Converter.app/Contents/Info.plist"; do
    [[ -e "$payload/$f" ]] || finish 70 "The installer is incomplete (missing $f)."
done
clt_ready() { [[ -x "$clt/usr/bin/clang" && -x "$clt/usr/bin/ld" && -x "$clt/usr/bin/python3" && -d "$clt/SDKs/MacOSX.sdk" ]]; }
if [[ $check == 1 ]]; then
    clt_ready && echo "@C tools yes" || echo "@C tools no"
    [[ $have_cache == YES ]] && echo "@C libraries yes" || echo "@C libraries no"
    echo "@C converter $(/usr/bin/plutil -extract CFBundleShortVersionString raw "$converter/Contents/Info.plist" 2>/dev/null || echo no)"
    echo "@C free ${free_gb:-0}"
    [[ -n "$at" ]] && echo "@C at $at"
    exit 0
fi
/bin/ps -axo comm= | /usr/bin/grep -F "$converter/Contents/" >/dev/null &&
    finish 75 "Apple Silicon App Converter is open. Quit it, then try again."

# ------------------------------------------------- 1. Command Line Tools
step 1 "Looking for Apple's Command Line Tools"
if clt_ready; then
    part_done 1 "Already installed"
else
    step 1 "Click Install in the window from macOS. Apple's window shows the download."
    /usr/bin/xcode-select --install 2>&1 || true
    # Apple's window is a program of its own: when it is gone and the tools are not there, nobody is installing them.
    waited=0; gone=0
    until clt_ready; do
        sleep 2; waited=$((waited + 2))
        if /bin/ps -axo comm= | /usr/bin/grep -F "Install Command Line Developer Tools" >/dev/null; then gone=0; else gone=$((gone + 2)); fi
        (( gone >= 60 )) && finish 75 "Apple's Command Line Tools were not installed. Try again and click Install in the window from macOS."
        (( waited >= 7200 )) && finish 75 "The Command Line Tools were not installed within two hours. Try again when they are."
    done
    part_done 1 "Installed"
fi

# --------------------------------------------- 2. converter and runtime
step 2 "Copying the converter"
mkdir -p "$apps" "$support" || finish 73 "Cannot create folders in your home folder."
new="$support/.converter-new"; rm -rf "${new:?}"; mkdir "$new" && new="$new/Apple Silicon App Converter.app" || finish 73 "Cannot create folders in your home folder."
/usr/bin/ditto --noqtn "$payload/Apple Silicon App Converter.app" "$new" || finish 73 "Cannot install the converter."
res="$new/Contents/Resources"
rm -rf "$res/kit"
/usr/bin/ditto --noqtn "$payload/kit" "$res/kit" || finish 73 "Cannot install the converter's runtime kit."
for f in prepare-app.sh prepare-program.sh launch-info.py seal.py guard-updates.sh keep-copy.sh where.sh update-tools.sh; do
    cp "$payload/$f" "$res/" && chmod 755 "$res/$f" || finish 73 "Cannot install the converter's runtime kit."
done
/usr/bin/xattr -cr "$new" 2>/dev/null
/usr/bin/codesign --force --deep --sign - "$new" >/dev/null 2>&1 || finish 73 "Cannot sign the converter locally."
# An earlier converter is renewed where it is. Only its contents are changed: that needs no rights for the folder it is in
# (Utilities belongs to the system), and a picture the user gave it in Finder stays.
if [[ -e "$converter" ]]; then
    rm -rf "$converter/.old"
    mv "$converter/Contents" "$converter/.old" || finish 73 "macOS does not allow a change to the converter in $(dirname "$converter"). Move it to the Trash and try again."
    mv "$new/Contents" "$converter/Contents" || { mv "$converter/.old" "$converter/Contents"; finish 73 "Cannot replace the previous converter."; }
    rm -rf "$converter/.old"; /usr/bin/touch "$converter"
else
    mv "$new" "$converter" || finish 73 "Cannot install the converter."
fi
rm -rf "${support:?}/.converter-new"
res="$converter/Contents/Resources"
# What converted apps need of the converter lies in the Library, wherever the converter is.
/bin/bash "$res/keep-copy.sh" || finish 73 "Cannot copy the converter's parts to your Library folder."
/bin/bash "$res/update-tools.sh" "$res/kit/bin" || echo "WARNING: some tools of converted apps keep an older translator."
# The original command-line runner, for Terminal use.
rm -rf "$support/hao-cli"; mkdir -p "$support/hao-cli" && own_copy "$payload/kit/bin" "$support/hao-cli" ||
    finish 73 "Cannot install the hao command."
echo "Installed: $converter"
echo "Installed: $support/hao-cli/hao"
echo "@C at $converter"
part_done 2 "Installed in $(dirname "$converter" | /usr/bin/sed "s#^$home/#your home folder, #")"

# ------------------------------------------- 3. ARM system libraries
step 3 "Looking for Apple's ARM system libraries"
if [[ "$have_cache" == YES ]]; then
    libraries="Already there"
else
    # A lock left by a crash or a power cut would block every later try.
    /usr/bin/pgrep -f "$payload/scripts/fetch-guest-cache.sh" >/dev/null || rmdir "$support/guest-cache"/.fetch-*.lock 2>/dev/null
    step 3 "Asking Apple for the download"
    out="$support/.fetch-result"
    # Like all other parts it is copied before it is used. In an image from the internet it carries the mark of a download, and macOS
    # holds such a program back until somebody answers a question that does not name this installer: it looked like working for ever.
    # fetch-guest-cache.sh compares its SHA-256 before the first use.
    helper="$support/.ipsw"
    own_copy "$payload/tools/ipsw" "$helper" && chmod 755 "$helper" || finish 73 "Cannot copy the download helper to your Library folder."
    INTEL_HAO_IPSW="$helper" /bin/bash "$payload/scripts/fetch-guest-cache.sh" \
        "$payload/releases/prebuilt-tahoe.json" "$support/guest-cache" > "$out" & child=$!
    got=0; last=0; checking=0; still=0
    while kill -0 "$child" 2>/dev/null; do
        sleep 1
        got=$(/usr/bin/du -skc "$support/guest-cache"/*__* 2>/dev/null | /usr/bin/awk 'END {printf "%.0f", $1 * 1024}'); got=${got:-0}
        [[ $last == 0 && $got -gt 0 ]] && step 3 "Downloading from Apple"
        if [[ $got != "$last" ]]; then echo "@B $got $libraries_bytes"; [[ $still -ge 90 ]] && step 3 "Downloading from Apple"; still=0; else still=$((still + 1)); fi
        [[ $still == 90 && $checking == 0 ]] && step 3 "Nothing has arrived for a while. Is there a window from macOS behind this one, or no internet connection?"
        last=$got
        if [[ $checking == 0 && $got -ge $libraries_bytes ]]; then step 3 "Checking the download"; checking=1; fi
    done
    wait "$child"; ok=$?; child=""
    cache_dir=$(/usr/bin/tail -n 1 "$out"); rm -f "$out"
    [[ $ok == 0 ]] || finish 74 "The ARM system libraries could not be downloaded. Check the internet connection and try again; finished files are kept."
    /bin/bash "$payload/scripts/prepare-hao-guest-root.sh" "$cache_dir" "$support/guest-root" >/dev/null ||
        finish 74 "The ARM system libraries could not be set up."
    libraries="Downloaded and checked"
    # Unfinished files of earlier tries, which cannot be continued: of no use once everything is there.
    rm -rf "${support:?}/guest-cache/.interrupted-partials"
fi
[[ -e "$support/guest-root/System/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e" ]] ||
    finish 74 "The ARM system libraries are missing after setup."
part_done 3 "$libraries"

# ------------------------------------------------------- 4. self-test
step 4 "Converting and starting a small Apple silicon app"
rm -f /tmp/helloarm.out
try=$(/usr/bin/mktemp -d "$support/selftest.XXXXXX") || finish 73 "Cannot create a folder in your Library folder."
own_copy "$payload/selftest/HelloArm.app" "$try/original/HelloArm.app" || finish 73 "Cannot copy the test app."
test_out=$(/bin/bash "$res/prepare-app.sh" --out "$try" "$try/original/HelloArm.app" 2>&1)
echo "$test_out" | /usr/bin/tail -n 4 | /usr/bin/sed "s/^/    /"      # indented: its DONE is not ours
[[ "$test_out" == *"DONE: "* ]] || finish 76 "The converter could not prepare the test app on this Mac."
"$try/HelloArm.app/Contents/MacOS/HelloArm" quit >/dev/null 2>&1 &
child=$!
for _ in {1..60}; do [[ -s /tmp/helloarm.out ]] && break; kill -0 "$child" 2>/dev/null || break; sleep 1; done
wait "$child" 2>/dev/null; child=""
if /usr/bin/grep -q "started arm64" /tmp/helloarm.out 2>/dev/null; then
    part_done 4 "The test app ran on this Mac"
else
    finish 76 "The converter is installed, but the test app did not run. Apps will probably not work on this Mac."
fi

finish 0 "Ready. Open 'Apple Silicon App Converter' and drag an Apple silicon app into its window."
