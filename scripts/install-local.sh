#!/bin/bash
# Put the apps from dist/ into ~/Applications, or where they were moved to, and the new runtime into converted apps that are not
# running. Replaced apps go to build/replaced/.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
kit="$root/build/kit/bin"; apps="$HOME/Applications"; support="$HOME/Library/Application Support/Intel-Hao-Xcode27"
old="$root/build/replaced/$(date +%Y%m%d-%H%M%S)"; mkdir -p "$old" "$support"
# An app that is there already is renewed where it is, by its contents: Utilities belongs to the system, and a picture stays.
for a in "Apple Silicon App Converter.app" "Install Apple Silicon Apps on Intel Mac.app"; do
    codesign --verify --deep "$root/dist/$a"
    at="$apps/$a"; for d in "$apps" /Applications/Utilities /Applications; do [[ -d "$d/$a" ]] && { at="$d/$a"; break; }; done
    if [[ "$a" == *Converter.app ]]; then w=$(/bin/bash "$root/converter/where.sh"); [[ -n "$w" ]] && at="$w"; fi
    if ps -axo comm= | grep -F "$at/Contents/" >/dev/null; then echo "is open, quit it first: $at"; exit 1; fi
    if [[ -d "$at" ]]; then
        mkdir -p "$old/$a"; ditto --noqtn "$root/dist/$a/Contents" "$at/.new"
        mv "$at/Contents" "$old/$a/Contents"; mv "$at/.new" "$at/Contents"
    else ditto --noqtn "$root/dist/$a" "$at"; fi
    touch "$at"
    echo "installed: $at $(plutil -extract CFBundleShortVersionString raw "$at/Contents/Info.plist")"
    [[ "$a" == "Apple Silicon App Converter.app" ]] && /bin/bash "$at/Contents/Resources/keep-copy.sh"
done
# The translator for use in Terminal, as the installer puts it there
if [[ -d "$support/hao-cli" ]]; then rm -rf "$support/hao-cli"; ditto --noqtn "$kit" "$support/hao-cli"; echo "updated: $support/hao-cli"; fi
for r in "$apps/Apple Silicon Apps (converted)"/*.app/Contents/MacOS/HaoRuntime /Applications/*.app/Contents/MacOS/HaoRuntime; do
    [[ -f "$r/libhao.dylib" && -L "$r/converter" ]] || continue   # only apps made by the converter: never Xcode
    app=${r%/Contents/MacOS/HaoRuntime}
    # comm: the program's own path. With the arguments (command) any shell that only mentions the app would count.
    if ps -axo comm= | grep -F "$app/Contents/" >/dev/null; then echo "running, not updated: $app"; continue; fi
    /bin/bash "$root/scripts/update-app.sh" "$app" || true
done
