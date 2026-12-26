#!/bin/bash
# many-types.sh N: a Swift program with N types whose functions macOS calls through their metadata (hashing, comparing,
# describing, sorting), so that the table of entry points (runtime/src/swiftmeta.c, ISLAND_PIECE) has many pieces.
n=$1
echo 'protocol P { func number() -> Int }'
for ((i = 0; i < n; i++)); do
    echo "struct T$i: P, Hashable, CustomStringConvertible { var a = $i; var s = \"t$i\"; func number() -> Int { a }; var description: String { \"T$i\" }; static func == (l: T$i, r: T$i) -> Bool { l.a == r.a }; func hash(into h: inout Hasher) { h.combine(a) } }"
done
echo '@inline(never) func check<T: P & Hashable & CustomStringConvertible>(_ v: T, _ i: Int) -> Bool { let s: Set<T> = [v, v]; let d = [AnyHashable(v): i]; return s.count == 1 && d[AnyHashable(v)] == i && v.number() == i && "\(v)" == "T\(i)" }'
echo 'var good = 0'
for ((i = 0; i < n; i++)); do echo "if check(T$i(), $i) { good += 1 }"; done
echo 'print("types ok", good)'
