#!/bin/bash
# Gives converted apps the translator built here, without converting them again. The apps must be closed.
# Usage: scripts/update-app.sh [--seal] /Applications/Some.app ...     (after scripts/build.sh)
#   --seal  also renews the app's file list (converter/seal.py), for apps converted before 2.4 whose helper programs do
#           not get the app's permissions. It changes the app's identity once: macOS forgets the permissions given to it.
# Always, without a change of identity: macOS can name the app, so it asks for permissions instead of refusing (2.5).
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"; kit="$root/build/kit"; bad=0; seal=0
[[ "${1:-}" == --seal ]] && { seal=1; shift; }
[[ -f "$kit/bin/libhao.dylib" ]] || { echo "Run scripts/build.sh first."; exit 1; }
for app in "$@"; do
    app="${app%/}"; rt="$app/Contents/MacOS/HaoRuntime"; ok=1
    [[ -f "$rt/libhao.dylib" && -L "$rt/converter" ]] || { echo "$app: not a converted app"; bad=1; continue; }
    if /bin/ps -axo comm= | /usr/bin/grep -F "$app/Contents/" >/dev/null; then echo "$app: is open, quit it first"; bad=1; continue; fi
    for f in libhao.dylib libhao_identity.dylib libhao_swift_compat.dylib libhao_metal.dylib; do
        [[ -f "$kit/bin/$f" ]] || continue
        cp "$kit/bin/$f" "$rt/.new" && mv -f "$rt/.new" "$rt/$f" || ok=0
    done
    /Library/Developer/CommandLineTools/usr/bin/python3 -I "$root/converter/launch-info.py" "$kit/tools" "$app" || ok=0
    how=(); [[ $seal == 0 ]] && how=(--name-only)   # alone it keeps the identity
    /Library/Developer/CommandLineTools/usr/bin/python3 -I "$root/converter/seal.py" "$kit/tools" "$app" ${how[@]+"${how[@]}"} || ok=0
    /bin/bash "$root/converter/guard-updates.sh" "$kit" "$app" || ok=0
    if [[ $ok == 1 ]]; then echo "$app: updated"; else echo "$app: NOT completely updated"; bad=1; fi
done
/bin/bash "$root/converter/update-tools.sh" "$kit/bin" || bad=1
exit $bad
