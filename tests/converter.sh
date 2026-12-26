#!/bin/bash
# The converter without its window: names, replacing, refusing, cancelling, the Desktop when Applications is not allowed.
# Needs dist/ (scripts/build.sh). Works in a temporary folder; about 20 seconds.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tool="$root/dist/Apple Silicon App Converter.app/Contents/Resources"
clt=/Library/Developer/CommandLineTools; export SDKROOT="$clt/SDKs/MacOSX.sdk"
w=$(mktemp -d); w=$(cd "$w" && pwd -P); trap 'rm -rf "${w:?}"' EXIT
mkdir -p "$w/home/Desktop" "$w/home/Library/Application Support/Intel-Hao-Xcode27" "$w/out" "$w/same"
ln -s "$HOME/Library/Application Support/Intel-Hao-Xcode27/guest-root" "$w/home/Library/Application Support/Intel-Hao-Xcode27/guest-root"
export HOME="$w/home"; sup="$HOME/Library/Application Support/Intel-Hao-Xcode27"
app="$w/Hello.app"; mkdir -p "$app/Contents/MacOS"
"$clt/usr/bin/clang" -arch arm64 -mmacosx-version-min=11.0 -fobjc-arc -O1 "$root/selftest/HelloArm.m" -framework Cocoa -o "$app/Contents/MacOS/HelloArm" || exit 1
cp "$root/selftest/Info.plist" "$app/Contents/"
plutil -insert LSEnvironment -json '{"HELLO_TEST":"kept"}' "$app/Contents/Info.plist"; codesign -f -s - "$app" 2>/dev/null
fail=0
check() { # NAME PATTERN TEXT
    if grep -qE -- "$2" <<<"$3"; then echo "ok    $1"; else echo "FAIL  $1"; tail -4 <<<"$3"; fail=1; fi
}
conv() { /bin/bash "$tool/prepare-app.sh" "$@" 2>&1; }
r=$(conv --progress --out "$w/out" "$app")
check "converts, with progress"              '^DONE: .*/out/Hello\.app$' "$r"
check "progress reaches 1"                   '^@P 1 ' "$r"
check "it reaches the converter's parts in the Library" '^prepare-program' "$([[ ! -L "$sup/converter" ]] && ls "$w/out/Hello.app/Contents/MacOS/HaoRuntime/converter/" | grep prepare-program)"
check "the converted app has an Intel part"  'x86_64' "$(lipo -archs "$w/out/Hello.app/Contents/MacOS/HelloArm")"
c="$w/out/Hello.app/Contents"; buddy=/usr/libexec/PlistBuddy
check "macOS starts it with the translator's switch" '^YES$' "$($buddy -c 'Print :LSEnvironment:OBJC_DISABLE_TAG_OBFUSCATION' "$c/Info.plist" 2>&1)"
check "the app's own start settings are kept" '^kept$' "$($buddy -c 'Print :LSEnvironment:HELLO_TEST' "$c/Info.plist" 2>&1)"
check "the signature covers the new Info.plist" '^same$' "$(/usr/bin/python3 -I "$root/tests/bound-info.py" "$root/runtime/tools" "$c/MacOS/HelloArm" "$c/Info.plist" 2>&1)"
old="$w/oldhome/Library/Application Support/Intel-Hao-Xcode27/arm-programs/1/root/HaoRuntime"; mkdir -p "$old"; echo old > "$old/libhao.dylib"
HOME="$w/oldhome" /bin/bash "$root/converter/update-tools.sh" "$root/build/kit/bin" >/dev/null
check "prepared tools get the new translator"  '^same$' "$(cmp -s "$old/libhao.dylib" "$root/build/kit/bin/libhao.dylib" && echo same)"
check "an earlier converted copy is replaced and kept" '^REPLACED: .*/replaced/Hello ' "$(conv --out "$w/out" "$app")"
# an app with a helper program, a tool among its resources and an app inside it: macOS must find the seal of all in order
t="$w/Tools.app"; ditto "$app" "$t"; mkdir -p "$t/Contents/Helpers" "$t/Contents/Resources/bin" "$t/Contents/Library/LoginItems"
echo 'int main(void){return 7;}' > "$w/t.c"; "$clt/usr/bin/clang" -arch arm64 -O1 "$w/t.c" -o "$t/Contents/Helpers/helper"
cp "$t/Contents/Helpers/helper" "$t/Contents/Resources/bin/tool"; ditto "$app" "$t/Contents/Library/LoginItems/Inner.app"
codesign -f -s - "$t/Contents/Helpers/helper" "$t/Contents/Resources/bin/tool" "$t" 2>/dev/null
"$clt/usr/bin/clang" "$root/tests/sealed.c" -o "$w/sealed" -framework Security -framework CoreFoundation
r=$(conv --out "$w/out" "$t"); c="$w/out/Tools.app"
check "an app with helpers converts"         'prepared: 4, not prepared: 0' "$r"
# every file marked as executable: a program is found by its content, also one with two ARM parts, and nothing else is taken for one
m="$w/Marked.app"; ditto "$t" "$m"; for i in {1..300}; do echo "text $i" > "$m/Contents/Resources/$i.txt"; done; : > "$m/Contents/Resources/empty"
"$clt/usr/bin/clang" -arch arm64 -arch arm64e -O1 "$w/t.c" -o "$m/Contents/Helpers/two parts" 2>/dev/null; "$clt/usr/bin/clang" -arch arm64 -dynamiclib -O1 "$w/t.c" -o "$m/Contents/Helpers/library.dylib"
chmod -R a+x "$m"; codesign -f -s - "$m/Contents/Helpers/two parts" "$m/Contents/Helpers/library.dylib" "$m" 2>/dev/null
check "finds the programs among many marked files" 'prepared: 5, not prepared: 0' "$(conv --out "$w/out" "$m")"
check "macOS accepts its file list"          '^valid$' "$("$w/sealed" "$c")"
check "and that of the app inside it"        '^valid$' "$("$w/sealed" "$c/Contents/Library/LoginItems/Inner.app")"
"$clt/usr/bin/clang" "$root/tests/named.c" -o "$w/named" -framework Security -framework CoreFoundation
x86_hash() { codesign -dvvv --arch x86_64 "$1" 2>&1 | sed -n 's/^CDHash=//p'; }
check "macOS can name it, by its Intel part alone" '^same same$' "$(for a in "$c" "$c/Contents/Library/LoginItems/Inner.app"; do
    [[ "$("$w/named" "$a")" == "cdhash H\"$(x86_hash "$a")\"" ]] && echo same || "$w/named" "$a"; done | paste -sd' ' -)"
check "doing it again changes nothing"       'name now: 0, file lists renewed: 0' "$(/usr/bin/python3 -I "$root/converter/seal.py" "$root/build/kit/tools" "$c" 2>&1)"
id() { codesign -dvvv --arch x86_64 "$1" 2>&1 | grep '^CDHash='; }; before=$(id "$c")
cp "$root/build/kit/bin/libhao_identity.dylib" "$c/Contents/MacOS/HaoRuntime/libhao.dylib"
check "a new translator keeps the identity"  '^valid same$' "$("$w/sealed" "$c") $([[ "$(id "$c")" == "$before" ]] && echo same)"
echo x >> "$c/Contents/Resources/bin/tool"
check "a changed tool is still noticed"      '^not valid: -67054$' "$("$w/sealed" "$c")"
# a sandboxed app that may write to one folder: converted it still may, and nowhere else
s="$w/Boxed.app"; mkdir -p "$s/Contents/MacOS" "$w/allowed"
plutil -create xml1 "$s/Contents/Info.plist"; for kv in CFBundleIdentifier=local.apple-silicon-apps.sandbox-test CFBundleName=Boxed CFBundleExecutable=boxed CFBundlePackageType=APPL; do
    plutil -insert "${kv%%=*}" -string "${kv#*=}" "$s/Contents/Info.plist"; done
/usr/bin/python3 -I -c 'import plistlib,sys; plistlib.dump({"com.apple.security.app-sandbox":True,"com.apple.security.temporary-exception.files.absolute-path.read-write":[sys.argv[1]+"/"]},open(sys.argv[2],"wb"))' "$w/allowed" "$w/boxed.plist"
"$clt/usr/bin/clang" -arch arm64 -mmacosx-version-min=11.0 -O1 "$root/tests/boxed.c" -framework CoreFoundation -o "$s/Contents/MacOS/boxed"
codesign -f -s - --entitlements "$w/boxed.plist" "$s" 2>/dev/null; conv --out "$w/out" "$s" > "$w/log"
check "a sandboxed app keeps its exceptions"  '^allowed ok, elsewhere refused$' "$(perl -e 'alarm 20; exec @ARGV; die "could not start: $!"' "$w/out/Boxed.app/Contents/MacOS/boxed" "$w/allowed/f" "$w/elsewhere" 2>&1)"
ditto "$app" "$w/same/Hello.app"
check "original in the same folder: other name" 'DONE: .*/same/Hello \(converted\)\.app$' "$(conv --out "$w/same" "$w/same/Hello.app")"
check "the original is not changed"          '^arm64$' "$(lipo -archs "$w/same/Hello.app/Contents/MacOS/HelloArm")"
check "already converted"                    '^ALREADY: ' "$(conv --out "$w/out" "$w/out/Hello.app")"
check "the copy in the Library converts too"  '^DONE: ' "$(mkdir "$w/lib"; /bin/bash "$sup/converter/prepare-app.sh" --out "$w/lib" "$app" 2>&1)"
check "Intel app"                            '^NATIVE: ' "$(conv --out "$w/out" /System/Applications/Calculator.app)"
check "not an app"                           '^FAILED: ' "$(conv --out "$w/out" "$w")"
ditto "$app" "$w/Changed.app"; plutil -replace CFBundleName -string x "$w/Changed.app/Contents/Info.plist"
check "changed after signing"                '^FAILED: The app was changed' "$(conv --out "$w/out" "$w/Changed.app")"
[[ -e "$w/out/Changed.app" ]] && { echo "FAIL  a refused app leaves nothing"; fail=1; }
check "Applications not allowed: the Desktop" 'DONE: .*/home/Desktop/Hello\.app$' \
    "$(sandbox-exec -p '(version 1)(allow default)(deny file-write* (subpath "/Applications"))' /bin/bash "$tool/prepare-app.sh" "$app" 2>&1)"
# the file an app comes in
mkdir "$w/pack" "$w/two" "$w/fromzip" "$w/fromdmg"; ditto -c -k --sequesterRsrc --keepParent "$app" "$w/pack/Hello-1.0.zip"
r=$(conv --progress --out "$w/fromzip" "$w/pack/Hello-1.0.zip")
check "an app in a .zip"                     '^DONE: .*/fromzip/Hello\.app$' "$r"; check "with its own name" '^@N Hello$' "$r"
hdiutil create -quiet -srcfolder "$app" -volname Hello "$w/pack/Hello.dmg"
check "an app in a .dmg"                     '^DONE: .*/fromdmg/Hello\.app$' "$(conv --out "$w/fromdmg" "$w/pack/Hello.dmg")"
check "the disk image is closed again"       '^closed$' "$(hdiutil info | grep -q "$w" && echo open || echo closed)"
ditto "$app" "$w/two/A.app"; ditto "$app" "$w/two/B.app"; ditto -c -k "$w/two" "$w/pack/two.zip"
check "a .zip with two apps"                 '^FAILED: There are 2 apps' "$(conv --out "$w/out" "$w/pack/two.zip")"
echo x > "$w/pack/broken.zip"; check "a damaged .zip" '^FAILED: The file could not be unpacked' "$(conv --out "$w/out" "$w/pack/broken.zip")"
/usr/bin/python3 -I -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],"w"); z.writestr("../../../../outside","x"); z.writestr("A.app/Contents/x","x")' "$w/pack/evil.zip"
conv --out "$w/out" "$w/pack/evil.zip" > /dev/null
check "a .zip cannot write elsewhere"        '^nothing$' "$(find "$w" -name outside | grep . || echo nothing)"
xattr -w com.apple.quarantine "0081;00000000;Test;" "$w/pack/Hello-1.0.zip"
check "a downloaded .zip: macOS is asked"    '^FAILED: macOS does not accept the original' "$(conv --out "$w/out" "$w/pack/Hello-1.0.zip")"
mkdir "$w/stop"; conv --out "$w/stop" "$app" > "$w/log" & p=$!
for _ in {1..100}; do ls -d "$sup"/work.* >/dev/null 2>&1 && break; sleep 0.05; done
pkill -TERM -P "$p" -f prepare-app.sh; wait "$p"; sleep 0.5
if [[ -z "$(ls "$w/stop")" ]] && ! ls -d "$sup"/work.* >/dev/null 2>&1; then echo "ok    cancelling leaves nothing"; else echo "FAIL  cancelling leaves nothing"; fail=1; fi
exit $fail
