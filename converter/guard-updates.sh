#!/bin/bash
# Apps with the updater "Sparkle" download a new version and leave its installation to Sparkle's program "Autoupdate". In a converted
# app that fails: Autoupdate takes orders only from an app its own maker signed (Sparkle 2.9 and 2.10, tried), and an older one might put
# the ARM-only version in the place of the converted app. So it is replaced by ours (autoupdate.c), which has the new version saved
# in the Downloads folder. Running this again changes nothing.
# Usage: guard-updates.sh KIT /path/to/converted.app
set -uo pipefail
ours="${1:?}/bin/autoupdate"; app="${2:?}"; n=0; bad=0
[[ -f "$ours" && -d "$app/Contents/MacOS/HaoRuntime" ]] || exit 1
while IFS= read -r -d '' f; do
    /usr/bin/cmp -s "$ours" "$f" && continue
    if cp "$ours" "$f.new" && chmod 755 "$f.new" && mv -f "$f.new" "$f"; then n=$((n + 1)); else rm -f "$f.new"; bad=1; fi
done < <(/usr/bin/find "$app/Contents" -type f -name Autoupdate -path '*Sparkle*.framework/*' -print0)
[[ $n == 0 ]] || echo "Updaters that save to Downloads now: $n"
exit $bad
