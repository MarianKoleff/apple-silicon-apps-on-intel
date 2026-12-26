#!/bin/bash
# Updates of converted apps: the updater's place is taken, new versions are caught, checked and saved. Needs build/kit and the ARM
# system libraries. Works in a temporary folder with a small web server on this Mac; no windows. About 15 seconds.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"; t="$root/tests"; kit="$root/build/kit"
clt=/Library/Developer/CommandLineTools; export PATH="$clt/usr/bin:$PATH" SDKROOT="$clt/SDKs/MacOSX.sdk"
[[ -x "$kit/bin/App Update Saver" ]] || { echo "run scripts/build.sh kit first"; exit 1; }
w=$(mktemp -d); w=$(cd "$w" && pwd -P); server=""
trap '[[ -n "$server" ]] && kill "$server" 2>/dev/null; rm -rf "${w:?}"' EXIT; cd "$w" || exit 1
mkdir -p home/sup down trash web home/Library/"Application Support"; ln -s "$HOME/Library/Application Support/Intel-Hao-Xcode27" real
fail=0
check() { if grep -qE -- "$2" <<<"$3"; then echo "ok    $1"; else echo "FAIL  $1"; tail -4 <<<"$3"; fail=1; fi; }
none() { [[ -z "$(ls -A "$1" | grep -vE "${2:-^$}")" ]] && echo nothing || ls -A "$1"; }
app() { # FOLDER BUILD VERSION [KEY=VALUE...]: an ARM app
    local a="$1/Little.app" kv; mkdir -p "$a/Contents/MacOS"; cp check_update "$a/Contents/MacOS/Little"; plutil -create xml1 "$a/Contents/Info.plist"
    for kv in CFBundleIdentifier=local.apple-silicon-apps.update-test CFBundleExecutable=Little CFBundlePackageType=APPL "CFBundleVersion=$2" "CFBundleShortVersionString=$3" "${@:4}"; do
        plutil -insert "${kv%%=*}" -string "${kv#*=}" "$a/Contents/Info.plist"; done
    codesign -f -s - "$a" 2>/dev/null
}
clang -arch arm64 -mmacosx-version-min=11.0 -fobjc-arc -O1 "$t/check_update.m" -framework Foundation -framework Security -o check_update || exit 1
swiftc -O "$t/feed_tool.swift" -o feed_tool </dev/null || exit 1
key=$(./feed_tool key secret)
python3 -I -u -c 'import http.server,functools,sys
s=http.server.ThreadingHTTPServer(("127.0.0.1",0),functools.partial(http.server.SimpleHTTPRequestHandler,directory="web")); print(s.server_port,flush=True); s.serve_forever()' > port 2>/dev/null & server=$!; disown
for _ in {1..50}; do [[ -s port ]] && break; sleep 0.1; done; base="http://127.0.0.1:$(cat port)"

# --- an app as the converter makes it, with a "saver" that only notes what it is told
app conv 90 1.9 "SUFeedURL=$base/feed.xml" "SUPublicEDKey=$key"
a="$w/conv/Little.app"; h="$a/Contents/MacOS/HaoRuntime"; mkdir -p "$h" stand/kit/bin
python3 "$kit/tools/hao-embed" --in-place --public-entitlements-only --x86-cache /System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld \
    --stub "$kit/bin/hao-stub" --bundle-runtime HaoRuntime "$a/Contents/MacOS/Little" > embed.log 2>&1 || { cat embed.log; exit 1; }
cp "$kit"/bin/libhao*.dylib "$h/"; ln -s "$w/real/guest-root" "$h/guest-root"; ln -s "$w/stand" "$h/converter"
printf '#!/bin/bash\nprintf "%%s|" "$@" >> "%s/told"; [[ -d "${3:-}" ]] && echo "there $(defaults read "$3/Contents/Info" CFBundleVersion)" >> "%s/told"\n' "$w" "$w" > "stand/kit/bin/App Update Saver"
chmod 755 "stand/kit/bin/App Update Saver"

# --- Squirrel: the app itself checks the new version
run() { : > told; HOME="$w/home" perl -e 'alarm 30; exec @ARGV' "$a/Contents/MacOS/Little" "$@" 2>&1; cat told; }
mkdir -p "home/Library/Application Support/Intel-Hao-Xcode27"; app new 100 1.10; app same 90 1.9
no='identifier "somebody.else"'; yes='identifier "local.apple-silicon-apps.update-test"'
r=$(run "$w/new/Little.app" "$no" both)
check "the app still hears no"                      '^answer -67050 error yes$' "$r"; check "the short form too" '^short -67050$' "$r"
check "a refused update goes to the saver"          "unpacked\|$a\|.*/updates/new\.[0-9]+\.0/Little\.app\|there 100" "$r"
check "an accepted one does not"                    '^answer 0 error no$' "$(run "$w/new/Little.app" "$yes" | paste -sd' ' -)"
check "nor does the same version"                   '^answer -67050 error yes$' "$(run "$w/same/Little.app" "$no" | paste -sd' ' -)"
check "nor another app"                             '^answer -67050 error yes$' "$(run /System/Applications/Calculator.app "$no" | paste -sd' ' -)"

# --- Tauri and others: the app puts the new version into its own place. The new one lies in a folder of any name.
fresh() { rm -rf new2; mkdir new2; cp -cR new/Little.app/. new2/unpacked; }
version() { defaults read "$1/Contents/Info" CFBundleVersion 2>&1 | tail -1; }
state() { echo "app $(version "$a") runtime $([[ -d "$h" ]] && echo yes) new $(version "$w/new2/unpacked")"; }
kept="unpacked\|$a\|.*/updates/new\.[0-9]+\.0/Little\.app\|there 100"; still='^app 90 runtime yes new 100$'
fresh; r=$(run move swap "$w/new2/unpacked" "$a" rename "$a" "$w/new2/old" rename "$w/new2/unpacked" "$a")
check "an app cannot exchange itself for the new version" '^swap Resource busy;rename Resource busy;rename Resource busy;$' "$r"
check "nothing has moved"                           "$still" "$(state)"
check "the new version goes to the saver, once"     '^1 1$' "$(grep -cE "$kept" <<<"$r") $(grep -c '^unpacked' <<<"$r")"
r=$(run move rename "$a" "$w/new2/old" rename "$w/new2/unpacked" "$a" rename "$w/new2/old" "$a")
check "nor by moving away first"                    '^rename done;rename Resource busy;rename No such file' "$r"; check "the app is back" "$still" "$(state)"; check "and the saver has the new one" "$kept" "$r"
r=$(run move swapat "$a" "$w/new2/unpacked"; run move at "$a" "$w/new2/old" at "$w/new2/unpacked" "$a")
check "nor with the other calls"                    '^swapat Resource busy; .*at done;at Resource busy;' "$(paste -sd' ' - <<<"$r")"; check "nothing has moved either" "$still" "$(state)"
r=$(run move swap "$w/new2/unpacked/Contents" "$a/Contents")
check "nor only its contents"                       '^swap Resource busy;$' "$r"; check "nothing has moved here" "$still" "$(state)"; check "the saver gets the whole app" "$kept" "$r"
r=$(run move replace "$w/new2/unpacked" "$a")
check "nor through macOS's file manager"   '^replace error;$' "$r"; check "the app is whole" '^app 90 runtime yes' "$(state)"; check "the saver has it from there too" "$kept" "$r"
fresh; r=$(run move files "$a" "$w/new2/old" files "$w/new2/unpacked" "$a")
check "nor by moving with it"                       '^files done;files error;$' "$r"; check "it is back again" "$still" "$(state)"
r=$(run move rename "$a" "$w/new2/Elsewhere.app"; version "$w/new2/Elsewhere.app"; mv "$w/new2/Elsewhere.app" "$a")
check "it may move somewhere else"                  '^rename done; 90$' "$(paste -sd' ' - <<<"$r")"
echo one > new2/one; echo two > new2/two
check "other files are renamed as always"           '^rename done;swap done;excl File exists;rename No such file or directory; two one$' \
    "$(run move rename "$w/new2/one" "$w/new2/three" swap "$w/new2/three" "$w/new2/two" excl "$w/new2/two" "$w/new2/three" rename "$w/new2/none" "$w/new2/x" | paste -sd' ' -) $(cat new2/three new2/two | paste -sd' ' -)"
rm -rf "home/Library/Application Support/Intel-Hao-Xcode27/updates"

# --- Sparkle: its installer is replaced
f="$a/Contents/Frameworks/Sparkle.framework/Versions/B"; mkdir -p "$f"; cp /usr/bin/true "$f/Autoupdate"
guard() { /bin/bash "$root/converter/guard-updates.sh" "$kit" "$a" 2>&1; echo "end $?"; }
check "Sparkle's installer is replaced"             '^Updaters.*: 1$' "$(guard)"; check "doing it again changes nothing" '^end 0$' "$(guard)"
: > told; "$f/Autoupdate" one two; check "ours starts the saver for the app around it" "^sparkle\|$a\|$" "$(cat told)"

# --- the saver
saver() { "$kit/bin/App Update Saver" --quiet --support "$w/home/sup" --downloads "$w/down" --trash "$w/trash" "$@" 2>&1; echo "end $?"; }
item() { # BUILD VERSION FILE SIGNATURE [MORE]
    printf '<item><sparkle:version>%s</sparkle:version><sparkle:shortVersionString>%s</sparkle:shortVersionString>%s<sparkle:deltas><enclosure url="%s/patch.delta" sparkle:deltaFrom="90" sparkle:edSignature="x"/></sparkle:deltas><enclosure url="%s/%s" length="10" sparkle:edSignature="%s"/></item>' "$1" "$2" "${5:-}" "$base" "$base" "$3" "$4"; }
feed() { { echo '<?xml version="1.0"?><rss xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle"><channel>'; cat; echo '</channel></rss>'; } > web/feed.xml; }
echo "version 100" > web/Little-1.10.zip; echo "version 110" > web/Little-1.11.zip; s100=$(./feed_tool sign secret web/Little-1.10.zip); s110=$(./feed_tool sign secret web/Little-1.11.zip)
item 90 1.9 Little-1.10.zip "$s100" | feed;           check "nothing newer"  'nothing newer' "$(saver sparkle "$a")"
item 100 1.10 Little-1.10.zip "$s110" | feed;         check "a file with a wrong signature is refused" 'NOT SAVED: .*not the one its maker signed' "$(saver sparkle "$a")"
item 100 1.10 Little-1.10.zip "" | feed;              check "one without a signature too" 'NOT SAVED: .*not signed' "$(saver sparkle "$a")"
item 100 1.10 Little.pkg "$s100" | feed;              check "a kind that cannot be converted" 'NOT SAVED: .*kind of file' "$(saver sparkle "$a")"
check "nothing was saved so far"                    '^nothing$' "$(none down)"
{ item 90 1.9 x.zip x; item 100 1.10 Little-1.10.zip "$s100"; item 120 1.12 beta.zip x '<sparkle:channel>beta</sparkle:channel>'
  item 130 1.13 later.zip x '<sparkle:minimumSystemVersion>99.0</sparkle:minimumSystemVersion>'; } | feed
check "the newest version for this Mac is saved"    "^SAVED: $w/down/Little-1.10.zip$" "$(saver sparkle "$a")"
check "it is the file, marked as downloaded"        '^version 100 .*Apple Silicon App Converter' "$(paste -sd' ' "$w/down/Little-1.10.zip") $(xattr -p com.apple.quarantine down/Little-1.10.zip)"
rm down/Little-1.10.zip; check "each version once"  'saved before' "$(saver sparkle "$a")"
echo mine > down/Little-1.10.zip; rm home/sup/updates/*.json
check "a file that is there stays"                  "^SAVED: $w/down/Little-1.10 \(2\).zip$" "$(saver sparkle "$a")"
item 110 1.11 Little-1.11.zip "$s110" | feed;         check "a later version" "^SAVED: $w/down/Little-1.11.zip$" "$(saver sparkle "$a")"
check "takes the place of the one saved before"     '^Little-1.10 \(2\).zip then Little-1.10.zip Little-1.11.zip$' "$(ls trash) then $(ls down | paste -sd' ' -)"
mkdir home/sup/updates/new.1.0; ln -s "$w/new/Little.app" home/sup/updates/new.1.0/; app home/sup/updates/new.999999.0 100 1.10
check "an unpacked version from nobody known"       'NOT SAVED: the maker of Little is not known' "$(saver unpacked "$a" "$w/home/sup/updates/new.999999.0/Little.app")"
check "its copy is removed, nothing else"           '^nothing$' "$(none home/sup/updates 'json|lock|log.txt|new.1.0')"
chmod 555 down; rm home/sup/updates/*.json
check "Downloads not allowed: it says so"          "^NOT SAVED: macOS did not allow access to the Downloads" "$(saver sparkle "$a")"; chmod 755 down
check "and nothing is left anywhere"                 '^nothing$' "$(none home/sup/updates 'json|lock|log.txt|new.1.0')"
exit $fail
