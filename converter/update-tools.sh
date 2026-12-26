#!/bin/bash
# Gives the prepared copies of Apple-silicon-only tools that converted apps start (arm-programs, prepare-program.sh)
# this converter's translator. Each copy has its own, so they kept the one they were made with. Tools may be running: a
# library is replaced by a new file, which the next start uses.
# Also keeps the shells that converted apps start (below).
# Usage: update-tools.sh KIT/bin
set -uo pipefail
bin="${1:?}"; umask 077; store="$HOME/Library/Application Support/Intel-Hao-Xcode27/arm-programs"; n=0; bad=0
[[ -f "$bin/libhao.dylib" ]] || exit 1
# Our copies of Apple's shells and three small helpers (runtime/src/arm_program.h): macOS adds no library to its own ones.
# Made on this Mac from this Mac's programs, and again after a macOS update.
shells="$HOME/Library/Application Support/Intel-Hao-Xcode27/shells"
if [[ -f "$bin/libhao_shell.dylib" ]] && mkdir -p "$shells"; then
    /usr/bin/cmp -s "$bin/libhao_shell.dylib" "$shells/libhao_shell.dylib" ||
        { cp "$bin/libhao_shell.dylib" "$shells/.new-$$" && mv -f "$shells/.new-$$" "$shells/libhao_shell.dylib"; } || bad=1
    for src in /bin/bash /bin/zsh /bin/dash /usr/bin/env /usr/bin/nice /usr/bin/nohup; do
        to="$shells/$(basename "$src")"
        [[ -f "$src" ]] || continue
        [[ -x "$to" && "$(cat "$to.from" 2>/dev/null)" == "$(/usr/bin/stat -f '%z %m' "$src")" ]] && continue
        new="$shells/.new-$$"
        /usr/bin/lipo -thin x86_64 "$src" -output "$new" 2>/dev/null || cp "$src" "$new"
        if chmod 755 "$new" && /usr/bin/codesign -f -s - "$new" 2>/dev/null && mv -f "$new" "$to"; then
            /usr/bin/stat -f '%z %m' "$src" > "$to.from"
        else bad=1; rm -f "$new"; fi
    done
fi
# Lists for translating ahead (runtime/src/ahead.inc) of programs not started for 90 days
ahead="$HOME/Library/Application Support/Intel-Hao-Xcode27/ahead"
[[ -d "$ahead" && ! -L "$ahead" ]] && /usr/bin/find "$ahead" -type f -name '????????????????' -mtime +90 -atime +90 -delete 2>/dev/null
[[ -d "$store" ]] || exit $bad
while IFS= read -r -d '' rt; do
    new=0
    [[ -f "$rt/libhao.dylib" ]] || continue
    for f in libhao.dylib libhao_identity.dylib libhao_swift_compat.dylib libhao_metal.dylib; do
        [[ -f "$bin/$f" && ! -L "$rt/$f" ]] && ! /usr/bin/cmp -s "$bin/$f" "$rt/$f" || continue
        if cp "$bin/$f" "$rt/.new-$$" && mv -f "$rt/.new-$$" "$rt/$f"; then new=1; else bad=1; rm -f "$rt/.new-$$"; fi
    done
    n=$((n + new))
done < <(/usr/bin/find "$store" -type d -name HaoRuntime -prune -print0 2>/dev/null)
[[ $n == 0 ]] || echo "Tools updated: $n"
exit $bad
