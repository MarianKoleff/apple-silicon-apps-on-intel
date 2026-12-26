#!/bin/bash
# Prints a Swift program that reads N computed values through key paths, then a few of macOS's own, whose accessors in the
# program only pass the result's place on to macOS. The entries through which macOS calls these are made at run time: there
# was room for 1024, and past that the result of these few was written elsewhere (SwiftUI's `dismiss`).
n=${1:-1300}
echo 'import Foundation'
echo 'struct S { var k: Int'
for ((i = 0; i < n; i++)); do echo "  var p$i: Int { k &+ $i }"; done
echo '}'
cat <<'S'
@inline(never) func get<R, T>(_ r: R, _ k: KeyPath<R, T>) -> T { r[keyPath: k] }
var bad = 0
@inline(never) func check(_ i: Int, _ ok: Bool) { if !ok { bad += 1; if bad < 4 { print("wrong value", i) } } }
let s = S(k: 7)
S
for ((i = 0; i < n; i++)); do echo "func f$i() { check($i, get(s, \\S.p$i) == $((i + 7))) }"; done
for ((i = 0; i < n; i++)); do echo "f$i()"; done
cat <<'S'
let parts = URLComponents(string: "https://example.com/a?b=c")!
let day = DateComponents(calendar: Calendar(identifier: .gregorian), timeZone: TimeZone(secondsFromGMT: 0), year: 2001, month: 1, day: 2)
check(-1, get(parts, \.url)?.absoluteString == "https://example.com/a?b=c"); check(-2, get(day, \.date)?.timeIntervalSinceReferenceDate == 86400)
check(-3, get(CharacterSet.decimalDigits, \.inverted).contains("a")); check(-4, get(DateComponents(), \.date) == nil)
print(bad == 0 ? "all right" : "\(bad) wrong")
S
