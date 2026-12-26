#!/bin/bash
# Converted apps need the converter's working parts whenever they start an Apple-silicon-only tool for the first time. They
# reach them at one fixed place in the Library, not inside the converter app, which people move, rename or delete.
# Copies the folder this script is in to that place (on the same disk it takes no space). Before 2.4.1 it was a link to the app.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd -P)"
place="$HOME/Library/Application Support/Intel-Hao-Xcode27/converter"
[[ ! -L "$place" && "$here" -ef "$place" ]] && exit 0
mkdir -p "$(dirname "$place")"
case "$here" in *.app/Contents/Resources) [[ -f "${here%/dist/*}/scripts/build.sh" ]] || printf '%s\n' "${here%/Contents/Resources}" > "$place-app" ;; esac   # for where.sh
new="$place.new-$$"; old="$place.old-$$"
trap 'rm -rf "${new:?}" "${old:?}"' EXIT
mkdir -p "$new" || exit 1
for f in kit prepare-app.sh prepare-program.sh launch-info.py seal.py guard-updates.sh update-tools.sh keep-copy.sh where.sh; do
    /usr/bin/ditto --clone --noqtn "$here/$f" "$new/$f" || exit 1
done
if [[ -e "$place" || -L "$place" ]]; then mv "$place" "$old" || exit 1; fi
mv "$new" "$place" || { mv "$old" "$place" 2>/dev/null; exit 1; }
