// A ring of optional slots, as networking libraries keep one (SwiftNIO's CircularBuffer): the slots hold tuples and structures
// whose own last part may be missing, so an empty slot is "nothing" of something that can be nothing itself.
import Foundation
final class Ref { let n: Int; init(_ n: Int) { self.n = n } }
struct Promise<T> { let future: Ref; init(_ r: Ref) { future = r } }
struct Buffer { var storage: Ref; var lo: UInt32 = 0, hi: UInt32 = 0; var mid: UInt16 = 0; var low: UInt8 = 0 }
enum IO { case bytes(Buffer), file(Ref) }
struct Ring<E> {
    var slots: ContiguousArray<E?>; var head = 0, tail = 0
    init(_ n: Int) { slots = ContiguousArray(repeating: nil, count: n) }
    mutating func append(_ e: E) { slots[tail] = e; tail = (tail + 1) & (slots.count - 1); if tail == head { grow() } }
    mutating func grow() {
        var n: ContiguousArray<E?> = []; n.reserveCapacity(slots.count * 2)
        n.append(contentsOf: slots[head..<slots.count]); if head > 0 { n.append(contentsOf: slots[0..<head]) }
        let c = slots.count; n.append(contentsOf: repeatElement(nil, count: c)); head = 0; tail = c; slots = n
    }
    mutating func pop() -> E? { if head == tail { return nil }; let e = slots[head]; slots[head] = nil; head = (head + 1) & (slots.count - 1); return e }
}
final class Holder<E> { var ring: Ring<E>; init(_ n: Int) { ring = Ring(n) } }
@inline(never) func use<E>(_ name: String, _ make: (Int) -> E) {
    var got = 0
    for round in 0..<40 {
        let h = Holder<E>(8); var other = Ring<E>(4)
        for i in 0..<(round % 12) { h.ring.append(make(i)); other.append(make(i)) }
        if round % 3 == 0 { while h.ring.pop() != nil { got += 1 } }
        let copy = h.ring; h.ring.append(make(1)); _ = other.pop(); withExtendedLifetime(copy) {}
    }
    print("ring ok", name, got)
}
let only = CommandLine.arguments.count > 1 ? Int(CommandLine.arguments[1])! : -1
if only < 0 || only == 0 { use("io,promise") { (IO.bytes(Buffer(storage: Ref($0))), $0 % 2 == 0 ? Optional(Promise<Void>(Ref($0))) : nil) } }
if only < 0 || only == 1 { use("int,promise") { ($0, $0 % 2 == 0 ? Optional(Promise<Void>(Ref($0))) : nil) } }
if only < 0 || only == 2 { use("promise") { $0 % 2 == 0 ? Optional(Promise<Void>(Ref($0))) : nil } }
if only < 0 || only == 3 { use("bytes") { [UInt8($0)] } }
if only < 0 || only == 4 { use("text,promise") { ("\($0)", $0 % 2 == 0 ? Optional(Ref($0)) : nil, $0) } }
