#!/bin/bash
# Prints where the converter app is on this Mac, whatever folder it was moved to and whatever it is called now; nothing if it
# is not there. In this order: where it was opened last (it notes that itself), the usual folders, Spotlight.
# INTEL_HAO_PLACES=FOLDER:FOLDER (for tests) replaces the usual folders and Spotlight.
set -uo pipefail
id=local.apple-silicon-apps.converter; name="Apple Silicon App Converter.app"
ours() { # is it the converter, and not a copy in the Trash, inside the installer or in a source folder?
    local d="$1"
    [[ "$(/usr/bin/plutil -extract CFBundleIdentifier raw "$d/Contents/Info.plist" 2>/dev/null)" == "$id" ]] || return 1
    case "$d" in */.Trash/*|*/.Trashes/*|*.app/*) return 1 ;; esac
    while d=$(dirname "$d"); [[ "$d" != / && "$d" != . ]]; do [[ -f "$d/scripts/build.sh" && -f "$d/converter/where.sh" ]] && return 1; done
    return 0
}
found() { if ours "$1"; then printf '%s\n' "$1"; exit 0; fi; }
note="$HOME/Library/Application Support/Intel-Hao-Xcode27/converter-app"
[[ -f "$note" ]] && found "$(cat "$note")"
IFS=: read -r -a places <<<"${INTEL_HAO_PLACES:-$HOME/Applications:/Applications/Utilities:/Applications:$HOME/Desktop:$HOME/Downloads}"
for d in "${places[@]}"; do found "$d/$name"; done
[[ -n "${INTEL_HAO_PLACES:-}" ]] && exit 0
while IFS= read -r d; do found "$d"; done < <(/usr/bin/perl -e 'alarm 10; exec @ARGV' /usr/bin/mdfind "kMDItemCFBundleIdentifier == '$id'" 2>/dev/null)
exit 0
