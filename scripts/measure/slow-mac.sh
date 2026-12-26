#!/bin/bash
# Where does the time go on this Mac? slow-mac.sh /Applications/Some.app     (a converted app; quit it first)
# Measures the Mac itself, the translator against Intel code, the start of the app and 40 seconds of its use. Only reads; opens the app.
# Needs the Command Line Tools and the installed converter, no administrator. About two minutes.
# The report has names of running programs and of functions, nothing of what is on the screen or in documents.
set -uo pipefail
app="${1:-}"; app="${app%/}"
out="${SLOW_MAC_OUT:-$HOME/Downloads/slow-mac.txt}"
hao="$HOME/Library/Application Support/Intel-Hao-Xcode27/hao-cli/hao"
clang=/Library/Developer/CommandLineTools/usr/bin/clang; export SDKROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk
[[ -n "$app" && -d "$app/Contents/MacOS/HaoRuntime" ]] || { echo "Give a converted app, for example: bash $0 /Applications/Some.app   (not one: ${app:-nothing given})"; exit 1; }
mine() { /bin/ps -axo pid=,comm= | /usr/bin/awk -v a="$app/Contents/" 'index($0, a) { print $1 }'; }
main_name=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$app/Contents/Info.plist")
main_pid() { /bin/ps -axo pid=,comm= | /usr/bin/awk -v a="$app/Contents/MacOS/$main_name" 'substr($0, index($0, "/")) == a { print $1; exit }'; }
if [[ -n "$(main_pid)" ]]; then echo "Please quit $(basename "$app" .app) first (Command-Q), then run this again."; exit 1; fi
w=$(/usr/bin/mktemp -d) || exit 1; trap 'rm -rf "${w:?}"' EXIT
exec 3>&1 >"$out" 2>&1
tell() { echo "$*" >&3; }
part() { echo; echo "== $*"; }

tell "1 of 4: looking at the Mac ..."
part "the Mac"
/usr/bin/sw_vers | /usr/bin/paste -sd' ' -
/usr/sbin/sysctl hw.model machdep.cpu.brand_string hw.physicalcpu hw.logicalcpu hw.memsize vm.swapusage vm.loadavg kern.boottime
/usr/bin/pmset -g therm; /usr/bin/pmset -g batt | head -3; /usr/bin/pmset -g | /usr/bin/grep -iE 'lowpower|gpuswitch|powermode'
/usr/bin/memory_pressure -Q 2>/dev/null
for k in reduceTransparency reduceMotion; do echo "$k $(/usr/bin/defaults read com.apple.universalaccess $k 2>/dev/null || echo 0)"; done
/usr/sbin/system_profiler SPDisplaysDataType -detailLevel mini | /usr/bin/grep -E 'Chipset|Metal|VRAM|Resolution|UI Looks|Main'
/bin/df -h "$HOME" | tail -1
echo "translator: $(/usr/bin/shasum "$app/Contents/MacOS/HaoRuntime/libhao.dylib" | cut -c1-12), converter $(/usr/bin/plutil -extract CFBundleShortVersionString raw "$HOME/Applications/Apple Silicon App Converter.app/Contents/Info.plist" 2>/dev/null)"
ls -l "$HOME/Library/Application Support/Intel-Hao-Xcode27/ahead" | /usr/bin/awk 'NR > 1 { n++; b += $5 } END { print "lists for translating ahead:", n + 0, "with", b + 0, "bytes" }'
busy() { /usr/bin/top -l 2 -s "$1" -o cpu -n 14 -stats pid,command,cpu,time,mem,state | /usr/bin/awk '/^Processes/ { n++ } n == 2' | /usr/bin/grep -vE '^(SharedLibs|MemRegions|VM|Networks|Disks)'; }
part "busy before the app is open"; busy 4

tell "2 of 4: Intel code against translated code ..."
part "the same program as Intel code and translated (milliseconds)"
cat > "$w/b.m" <<'E'
#import <Foundation/Foundation.h>
#include <math.h>
#include <pthread.h>
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static volatile uint64_t sink;
static void ints(void) { uint64_t x = 88172645463325252ull, s = 0; for (int i = 0; i < 60000000; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; s += x & (x >> 3); } sink = s; }
static void floats(void) { double s = 0; for (int i = 1; i < 20000000; i++) s += sqrt(i) * 1.0000001 / (s + 1.5); sink = (uint64_t)s; }
static void memory(void) { static uint32_t a[1 << 22]; uint32_t j = 1; for (int i = 0; i < 1 << 22; i++) a[i] = i * 2654435761u; for (int i = 0; i < 6000000; i++) j = a[(j + i) & ((1 << 22) - 1)]; sink = j; }
static void objects(void) { for (int k = 0; k < 40; k++) @autoreleasepool { NSMutableDictionary *d = [NSMutableDictionary new]; for (int i = 0; i < 5000; i++) d[[NSString stringWithFormat:@"k%d", i]] = @(i); sink = d.count; } }
@interface T : NSObject @property int v; @end
@implementation T @end
static void messages(void) { T *t = [T new]; for (int i = 0; i < 40000000; i++) t.v = t.v + 1; sink = t.v; }
static void *one(void *p) { ints(); return p; }
static void threads(void) { pthread_t t[8]; for (int i = 0; i < 8; i++) pthread_create(&t[i], 0, one, 0); for (int i = 0; i < 8; i++) pthread_join(t[i], 0); }
int main(void) { @autoreleasepool {
    struct { const char *n; void (*f)(void); } t[] = { {"integers", ints}, {"floats", floats}, {"memory", memory}, {"objects", objects}, {"messages", messages}, {"8 threads", threads} };
    for (int i = 0; i < 6; i++) { double b = 1e9; for (int k = 0; k < 3; k++) { double s = now(); t[i].f(); double e = now() - s; if (e < b) b = e; } printf("%s %.0f; ", t[i].n, b); } puts("");
} return 0; }
E
for a in x86_64 arm64; do "$clang" -arch $a -mmacosx-version-min=11.0 -O2 -fobjc-arc "$w/b.m" -framework Foundation -o "$w/b.$a" || echo "does not compile"; done
run() { /usr/bin/perl -e 'alarm 60; exec @ARGV' "$@"; }
echo "Intel       $(run "$w/b.x86_64")"; echo "translated  $(run "$hao" "$w/b.arm64" 2>&1)"
echo 'int main(void) { return 0; }' > "$w/e.c"; "$clang" -arch arm64 -O2 "$w/e.c" -o "$w/e"
for i in 1 2 3; do /usr/bin/perl -MTime::HiRes=time -e '$s=time; system(@ARGV); printf "empty translated program %.0f ms\n", (time-$s)*1000' "$hao" "$w/e"; done
/usr/bin/pmset -g therm | /usr/bin/grep Speed_Limit

# a window of the app on the screen: size and owner only, no titles, no picture
cat > "$w/win.m" <<'E'
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
int main(int c, char **v) { @autoreleasepool { double end = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9 + 90;
    while (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9 < end) { @autoreleasepool {
        for (NSDictionary *d in CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, 0)))
            if ([d[(id)kCGWindowOwnerPID] intValue] == atoi(v[1]) && [d[(id)kCGWindowLayer] intValue] == 0 && [d[(id)kCGWindowBounds][@"Height"] intValue] > 100) return 0;
        usleep(50000); } } return 1; } }
E
"$clang" -O1 -fobjc-arc "$w/win.m" -framework Foundation -framework CoreGraphics -o "$w/win"
seconds() { /usr/bin/perl -MTime::HiRes=time -e 'printf "%.2f", time'; }
since() { /usr/bin/perl -e 'printf "%.1f", $ARGV[1] - $ARGV[0]' "$1" "$(seconds)"; }
cpu() { local p; p=$(mine | /usr/bin/paste -sd, -); [[ -n "$p" ]] && /bin/ps -o pid=,time=,%cpu=,rss=,comm= -p "$p" | /usr/bin/sed "s#$app/Contents/##"; }
# the call graph is long: only the list of the places where threads really were, and the heaviest paths of the main thread
digest() { /usr/bin/awk '/^Call graph:/ { g = 1 } g && n < 150 { print substr($0, 1, 230); n++ } /^Total number in stack/ { g = 0 } /^Sort by top of stack/ { t = 1 } /^Binary Images/ { t = 0 } t { print substr($0, 1, 170) }' "$1"; }

tell "3 of 4: opening $(basename "$app" .app) ..."
part "start of the app"
s=$(seconds); /usr/bin/open "$app"
pid=""; for i in {1..200}; do pid=$(main_pid); [[ -n "$pid" ]] && break; sleep 0.1; done
[[ -n "$pid" ]] || { echo "did not start"; tell "The app did not start."; exit 1; }
echo "process after $(since "$s") s"
/usr/bin/sample "$pid" 8 5 -file "$w/start.txt" >/dev/null 2>&1 & sampler=$!
"$w/win" "$pid" && echo "window after $(since "$s") s" || echo "no window within 90 s"
wait "$sampler"
echo "processor time of its programs so far:"; cpu
part "start, first 8 seconds: where its threads were"; digest "$w/start.txt"

tell ""
tell "4 of 4: NOW PLEASE USE THE APP for 40 seconds: scroll, type, open a chat, whatever feels slow."
printf '\a' >&3
part "in use"
( /usr/bin/sample "$pid" 25 5 -file "$w/use.txt" >/dev/null 2>&1 ) & sampler=$!
for i in 1 2 3 4; do
    busy 6
    /usr/sbin/ioreg -r -d 1 -w 0 -c IOAccelerator | /usr/bin/grep -oE '"(Device Utilization %|GPU Activity\(%\)|vramFreeBytes|inUseVidMemoryBytes|IOClass)"=[^,}]*' | /usr/bin/paste -sd' ' -
    /usr/bin/pmset -g therm | /usr/bin/grep Speed_Limit; tell "   $((i * 10)) of 40 seconds"
done
wait "$sampler"; cpu; /usr/sbin/sysctl vm.swapusage
part "in use: where its threads were"; digest "$w/use.txt"
echo "== end"
tell "Done. The report is $out"
