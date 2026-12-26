#!/bin/bash
# A runtime for measuring, never for installing: build/profile/libhao.dylib notes where every running thread is, each millisecond,
# and writes it to stderr (runtime/src/profile.inc). Put it into a COPY of a converted app, start that with stderr to a file and run
#   scripts/profile-report.py FILE [build/profile/libhao.dylib]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"; b="$root/build/profile"; mkdir -p "$b"
clt=/Library/Developer/CommandLineTools; export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"
make -C "$root/runtime" -j"$(sysctl -n hw.physicalcpu)" B="$b" MACOS_MIN=26.0 HAO_MEASURE=-DHAO_PROFILE ALLOW_SIGNED_GUEST_ROOT_WITH_LV=1 \
    QUARANTINE_UNCERTIFIED_SWIFT_STORAGE=1 XCODE27_SETTINGS_NIL_RING=1 XCODE27_IBTOOL_COMPAT=1 "$b/libhao.dylib" > "$b/make.log" 2>&1 || { grep -n "error" "$b/make.log"; exit 1; }
echo "$b/libhao.dylib"
