#!/bin/bash
# Build everything from source:
#   build/kit/                                             runtime + tools the converter uses
#   dist/Apple Silicon App Converter.app
#   dist/Install Apple Silicon Apps on Intel Mac.app/.dmg  (needs vendor/ipsw: scripts/get-ipsw.sh)
# Usage: scripts/build.sh [kit]      "kit" stops after build/kit (enough for tests/run.sh)
# Needs an Intel Mac with macOS 26 and Apple's Command Line Tools.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
version=$(cat "$root/VERSION")
clt=/Library/Developer/CommandLineTools
export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"
converter="Apple Silicon App Converter.app"
installer="Install Apple Silicon Apps on Intel Mac.app"

# --- runtime (these flags are part of the product: see docs/HOW-IT-WORKS.md)
b="$root/build/runtime"; mkdir -p "$b"
make -C "$root/runtime" -j"$(sysctl -n hw.physicalcpu)" B="$b" MACOS_MIN=26.0 ALLOW_SIGNED_GUEST_ROOT_WITH_LV=1 \
    QUARANTINE_UNCERTIFIED_SWIFT_STORAGE=1 XCODE27_SETTINGS_NIL_RING=1 XCODE27_IBTOOL_COMPAT=1 \
    "$b/libhao.dylib" "$b/libhao_identity.dylib" "$b/libhao_swift_compat.dylib" "$b/libhao_shell.dylib" "$b/libhao_metal.dylib" "$b/hao" "$b/hao-stub" "$b/front/stub.o" \
    > "$root/build/make.log" 2>&1 || { tail -20 "$root/build/make.log"; exit 1; }

# --- kit
kit="$root/build/kit"; rm -rf "${kit:?}"; mkdir -p "$kit/bin/front" "$kit/tools"
cp "$b/libhao.dylib" "$b/libhao_identity.dylib" "$b/libhao_swift_compat.dylib" "$b/libhao_metal.dylib" "$b/libhao_shell.dylib" "$b/hao" "$b/hao-stub" "$kit/bin/"
strip -S "$kit/bin/libhao.dylib" 2>/dev/null; codesign -s - -f "$kit/bin/libhao.dylib" 2>/dev/null   # names this Mac's folders; build/runtime keeps the lines for atos
cp "$b/front/stub.o" "$kit/bin/front/"
for f in hao-embed hao_codesig.py hao_fat.py hao_macho.py hao_root.py stub_identity_gate.py; do cp "$root/runtime/tools/$f" "$kit/tools/"; done
swiftc -O -swift-version 5 -target x86_64-apple-macos26.0 "$root/converter/AppUpdateSaver.swift" -o "$kit/bin/App Update Saver" </dev/null
clang -arch x86_64 -mmacosx-version-min=11.0 -O2 -Wall "$root/converter/autoupdate.c" -o "$kit/bin/autoupdate"
echo "build/kit ready"
[[ "${1:-}" == kit ]] && exit 0

# --- apps: assembled and signed in a temporary folder (iCloud adds attributes that codesign rejects)
w=$(mktemp -d); trap 'rm -rf "${w:?}"' EXIT
name_app() { # APP: name and version in its Info.plist
    local n; n=$(basename "$1" .app)
    plutil -replace CFBundleName -string "$n" "$1/Contents/Info.plist"
    for k in CFBundleShortVersionString CFBundleVersion; do plutil -replace $k -string "$version" "$1/Contents/Info.plist"; done
}
sign() { xattr -cr "$1"; codesign --force --deep --sign - "$1" 2>/dev/null; codesign --verify --deep "$1"; }
window_app() { # SOURCE-FOLDER SOURCE.swift ICON APP: a native app (macOS 14 or newer starts it, so that it can say what is missing)
    local c="$4/Contents"; mkdir -p "$c/MacOS" "$c/Resources"
    cp "$root/$1/Info.plist" "$c/Info.plist"; name_app "$4"
    swiftc -O -swift-version 5 -parse-as-library -target x86_64-apple-macos14.0 "$root/$1/$2" \
        -o "$c/MacOS/$(plutil -extract CFBundleExecutable raw "$c/Info.plist")" </dev/null
    "$w/make-icon" "$3" "$w/$3.iconset"; iconutil -c icns "$w/$3.iconset" -o "$c/Resources/AppIcon.icns"
}
swiftc -O "$root/scripts/make-icon.swift" -o "$w/make-icon" </dev/null
mkdir "$w/shell"
window_app converter ConverterApp.swift converter "$w/shell/$converter"
cp -R "$w/shell/$converter" "$w/$converter"
cp -R "$kit" "$w/$converter/Contents/Resources/kit"
install -m 755 "$root/converter/prepare-app.sh" "$root/converter/prepare-program.sh" "$root/converter/launch-info.py" "$root/converter/seal.py" "$root/converter/guard-updates.sh" "$root/converter/keep-copy.sh" "$root/converter/where.sh" "$root/converter/update-tools.sh" "$w/$converter/Contents/Resources/"
sign "$w/$converter"
mkdir -p "$root/dist"
rm -rf "${root:?}/dist/$converter"; ditto --noqtn "$w/$converter" "$root/dist/$converter"
echo "dist/$converter $version"

ipsw="${IPSW:-$root/vendor/ipsw}"
want=$(plutil -extract ipsw.executable_sha256 raw -o - "$root/installer/payload/releases/tools-lock.json")
[[ -f "$ipsw" ]] || { echo "vendor/ipsw is missing: run scripts/get-ipsw.sh, then build again for the installer." >&2; exit 1; }
[[ "$(shasum -a 256 "$ipsw" | awk '{print $1}')" == "$want" ]] || { echo "vendor/ipsw has the wrong checksum" >&2; exit 65; }
window_app installer InstallerApp.swift installer "$w/$installer"
p="$w/$installer/Contents/Resources/payload"; mkdir -p "$p/tools" "$p/selftest/HelloArm.app/Contents/MacOS"
cp -R "$root/installer/payload/." "$p/"; cp "$root/LICENSE" "$p/licenses/apple-silicon-apps-on-intel-MIT.txt"
cp -R "$w/shell/$converter" "$p/"; cp -R "$kit" "$p/kit"
install -m 755 "$root/installer/install.sh" "$root/converter/prepare-app.sh" "$root/converter/prepare-program.sh" "$root/converter/launch-info.py" "$root/converter/seal.py" "$root/converter/guard-updates.sh" "$root/converter/keep-copy.sh" "$root/converter/where.sh" "$root/converter/update-tools.sh" "$p/"
install -m 755 "$ipsw" "$p/tools/ipsw"
clang -arch arm64 -mmacosx-version-min=11.0 -fobjc-arc -O1 "$root/selftest/HelloArm.m" -framework Cocoa -o "$p/selftest/HelloArm.app/Contents/MacOS/HelloArm"
cp "$root/selftest/Info.plist" "$p/selftest/HelloArm.app/Contents/"
codesign --force --sign - "$p/selftest/HelloArm.app" 2>/dev/null
# what may be given to others must not name the person who built it
if LC_ALL=C grep -rlaF -e "$HOME/" -e "$root" "$w/$installer"; then echo "these files name folders of this Mac: not packed" >&2; exit 1; fi
sign "$w/$installer"
rm -rf "${root:?}/dist/$installer"; ditto --noqtn "$w/$installer" "$root/dist/$installer"
"$root/scripts/make-dmg.sh" "$w/$installer" "$root/dist/${installer%.app}.dmg" "$w/make-icon"
echo "dist/$installer (and .dmg) $version"
