#!/bin/bash
# Download the pinned "ipsw" helper (blacktop/ipsw, MIT) into vendor/. The installer uses it to
# fetch Apple's ARM system libraries. Every step is checked against installer/payload/releases/tools-lock.json.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
lock="$root/installer/payload/releases/tools-lock.json"
field() { /usr/bin/plutil -extract "ipsw.$1" raw -o - "$lock"; }
check() { [[ "$(/usr/bin/shasum -a 256 "$1" | /usr/bin/awk '{print $1}')" == "$2" ]] || { echo "checksum mismatch: $1" >&2; exit 65; }; }
tmp=$(mktemp -d); trap 'rm -rf "${tmp:?}"' EXIT
/usr/bin/curl --fail --location --retry 3 --output "$tmp/ipsw.tar.gz" "$(field url)"
check "$tmp/ipsw.tar.gz" "$(field archive_sha256)"
mkdir "$tmp/x"; /usr/bin/tar -xzf "$tmp/ipsw.tar.gz" -C "$tmp/x" ipsw
check "$tmp/x/ipsw" "$(field release_executable_sha256)"
/usr/bin/lipo -thin x86_64 "$tmp/x/ipsw" -output "$tmp/ipsw"
check "$tmp/ipsw" "$(field executable_sha256)"
mkdir -p "$root/vendor"; /usr/bin/install -m 755 "$tmp/ipsw" "$root/vendor/ipsw"
echo "vendor/ipsw ready"
