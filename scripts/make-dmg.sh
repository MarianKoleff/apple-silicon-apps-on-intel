#!/bin/bash
# Puts the installer app on a disk image: a window with one icon to double-click.
# Usage: make-dmg.sh APP OUT.dmg MAKE-ICON [layout]
#   The look of the window is installer/dmg/DS_Store. "layout" makes that file again: it opens the image in Finder
#   (macOS asks once whether Finder may be controlled) and saves what Finder wrote.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
app=$1; out=$2; make_icon=$3
volume="Apple Silicon Apps"          # part of the layout: Finder finds the background through it
w=$(mktemp -d /private/tmp/dmg.XXXXXX); trap 'rm -rf "${w:?}"' EXIT
d="$w/image"; mkdir -p "$d/.background"
ditto --noqtn "$app" "$d/$(basename "$app")"
"$make_icon" background "$d/.background/background.tiff"
cp "$app/Contents/Resources/AppIcon.icns" "$d/.VolumeIcon.icns"
[[ -f "$root/installer/dmg/DS_Store" ]] && cp "$root/installer/dmg/DS_Store" "$d/.DS_Store"
if [[ "${4:-}" == layout ]]; then
    hdiutil create -quiet -ov -srcfolder "$d" -volname "$volume" -fs HFS+ -format UDRW "$w/rw.dmg"
    m=$(hdiutil attach -nobrowse -noautoopen "$w/rw.dmg" | awk -F'\t' '/\/Volumes\// {print $3}')
    [[ "$m" == "/Volumes/$volume" ]] || { echo "Another disk called $volume is mounted: $m" >&2; hdiutil detach -quiet "$m"; exit 1; }
    osascript - "$volume" "$(basename "$app")" <<'A'
on run {v, a}
    tell application "Finder"
        tell disk v
            open
            set w to container window
            set current view of w to icon view
            set toolbar visible of w to false
            set statusbar visible of w to false
            set bounds of w to {300, 200, 840, 616}
            set o to icon view options of w
            set arrangement of o to not arranged
            set icon size of o to 128
            set text size of o to 13
            set background picture of o to file ".background:background.tiff"
            set position of item a of w to {270, 150}
            update without registering applications
            delay 1
            close
            open                                    -- Finder keeps the size only of a window it opened with this look
            delay 1
            set bounds of container window to {300, 200, 841, 616}
            set bounds of container window to {300, 200, 840, 616}
            delay 2
            close
        end tell
    end tell
end run
A
    sync; sleep 1
    mkdir -p "$root/installer/dmg"; cp "$m/.DS_Store" "$root/installer/dmg/DS_Store"; cp "$m/.DS_Store" "$d/.DS_Store"
    hdiutil detach -quiet "$m"
fi
hdiutil create -quiet -ov -srcfolder "$d" -volname "$volume" -fs HFS+ -format UDRW "$w/final.dmg"
m="$w/mount"; mkdir "$m"; hdiutil attach -quiet -nobrowse -noautoopen -mountpoint "$m" "$w/final.dmg"
SetFile -a C "$m"; rm -rf "$m/.fseventsd"; hdiutil detach -quiet "$m"      # C: the disk has an icon of its own
hdiutil convert -quiet -ov "$w/final.dmg" -format ULFO -o "$out"
