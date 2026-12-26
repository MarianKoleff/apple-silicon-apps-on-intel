#!/bin/bash
# Stands in for ipsw in tests/installer.sh: "downloads" by copying the ARM libraries this Mac already has.
#   FAKE_REAL   the real ipsw     FAKE_FROM  the library folder to copy
#   FAKE_SLOW   1: at about 100 MB/s, to look at the progress; otherwise as quick copies
#   FAKE_FAIL   1: fails after the first two files
# With the mark of a download macOS holds a program back until somebody answers a question: here it fails.
/usr/bin/xattr -p com.apple.quarantine "$0" >/dev/null 2>&1 && { echo "held back by macOS: $0" >&2; exit 1; }
case "$1 $2" in
    "download ipsw") echo "https://updates.cdn-apple.com/not-a-real-download.ipsw"; exit 0 ;;
    "extract --remote") ;;
    *) exec "$FAKE_REAL" "$@" ;;
esac
while [[ $# -gt 0 ]]; do case "$1" in --output) out=$2; shift ;; --device) device=$2; shift ;; esac; shift; done
to="$out/$(basename "${FAKE_FROM%%/System/*}")/System/Library/dyld"; mkdir -p "$to"; n=0
for f in "$FAKE_FROM"/dyld_shared_cache_arm64e*; do
    b=$(basename "$f"); [[ -e "$to/$b" ]] && { echo "keeping $b" >&2; continue; }
    [[ "${FAKE_FAIL:-}" == 1 && $n == 2 ]] && { echo "connection lost" >&2; exit 1; }
    if [[ "${FAKE_SLOW:-}" == 1 ]]; then       # about 100 MB/s
        for (( k = 0; k * 64000000 < $(stat -f %z "$f"); k++ )); do
            dd if="$f" bs=64000000 skip=$k count=1 2>/dev/null >> "$to/.ipsw-$b.tmp"; sleep 0.6
        done
    else cp -c "$f" "$to/.ipsw-$b.tmp"; sleep 0.4; fi
    mv "$to/.ipsw-$b.tmp" "$to/$b"; n=$((n + 1))
done
