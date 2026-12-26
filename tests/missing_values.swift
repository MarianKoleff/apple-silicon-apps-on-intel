// "Nothing" in optionals of many shapes: made by generic code and read by specialized code, the other way round,
// and taken from a queue of a generic type until it is empty (an app never saw the end of one).
import Foundation

final class Ref { let n: Int; init(_ n: Int) { self.n = n } }
enum Plan { case none, trial(String), paid(String, Int) }
enum Kind: String { case a, b, c }
enum Mixed { case text(String), idle, busy }
struct S1 { var name: String?; var date: Date }
struct S2 { var url: URL?; var name: String }
struct S3 { var date: Date?; var kind: Kind; var url: URL? }
struct S4 { var plan: Plan; var date: Date?; var note: String? }
struct S5 { var ref: Ref?; var url: URL }
struct S6 { var list: [Int]?; var id: UUID; var name: String? }
struct S7 { var a: S2?; var b: S4; var c: Mixed }
struct S8 { var data: Data?; var date: Date }
struct S9 { var name: String; var n: Int }
struct Pair<A, B> { var a: A; var b: B }

@inline(never) @_semantics("optimize.sil.specialize.generic.never") func none<T>(_: T.Type) -> T? { nil }
@inline(never) @_semantics("optimize.sil.specialize.generic.never") func isNone<T>(_ v: T?) -> Bool { if case .none = v { return true }; return false }
@inline(never) @_semantics("optimize.sil.specialize.generic.never") func copies<T>(_ v: T?) -> [T?] { let a = [v, v]; return a + a }

final class Queue<Element> {
    var items: [Element] = []
    @inline(never) @_semantics("optimize.sil.specialize.generic.never")
    func pop() -> Element? { items.isEmpty ? nil : items.removeFirst() }
    @inline(never) @_semantics("optimize.sil.specialize.generic.never")
    func drain() -> Int { var n = 0; while n < 50, let x = pop() { n += 1; withExtendedLifetime(x) {} }; return n }
}
var wrong = 0
@inline(never) func fail(_ what: String, _ t: Any.Type) { wrong += 1; print("WRONG", what, t) }

// `missing_values N`: only the N-th shape. Without a number each shape gets a process of its own, eight at a time, so
// that a crash in one does not hide the others.
let only = CommandLine.arguments.count > 1 ? Int(CommandLine.arguments[1])! : -1
var shape = -1
@inline(__always) func check<T>(_ make: @autoclosure () -> T) {
    shape += 1
    if shape != only { return }
    let v = make()
    if !isNone(Optional<T>.none) { fail("specialized -> generic", T.self) }
    if case .some = none(T.self) { fail("generic -> specialized", T.self) }
    if !isNone(none(T.self)) { fail("generic -> generic", T.self) }
    if isNone(Optional(v)) { fail("a value", T.self) }
    if copies(Optional<T>.none).contains(where: { if case .some = $0 { return true }; return false }) { fail("copies", T.self) }
    let q = Queue<T>()
    q.items = [v, v, v]
    let n = q.drain()
    if n != 3 { fail("queue \(n)", T.self) }
}
@inline(__always) func levels<T>(_ v: T) {
    check(v); check(Optional(v)); check(Optional(Optional(v))); check(Optional<T>.none); check(Optional<T?>.none)
    check((v, 1)); check((Optional(v), Optional(S9(name: "n", n: 1)))); check((Optional<T>.none, Optional<S1>.none))
    check((Optional(Optional(v)), Optional<S4>.none)); check((Optional<T?>.none, Optional(Optional(S1(name: nil, date: Date())))))
    check(Pair(a: Optional(v), b: Optional<S6>.none)); check(Pair(a: Optional<T>.none, b: 1)); check(Optional(Pair(a: v, b: Optional<T>.none)))
}
let url = URL(string: "https://example.org/a/long/path")!, now = Date()
let s2 = S2(url: nil, name: "name"), s4 = S4(plan: .none, date: nil, note: nil)
levels("text"); levels(Ref(1)); levels([1, 2]); levels(url); levels(now); levels(Data([1, 2, 3])); levels(UUID())
levels(Plan.paid("a long enough text for an object", 2)); levels(Mixed.idle); levels(Kind.b); levels(7)
levels(S1(name: nil, date: now)); levels(s2); levels(S3(date: nil, kind: .a, url: nil)); levels(s4)
levels(S5(ref: nil, url: url)); levels(S6(list: nil, id: UUID(), name: nil)); levels(S7(a: nil, b: s4, c: .busy))
levels(S8(data: nil, date: now)); levels(S9(name: "n", n: 1))
if only >= 0 { exit(wrong == 0 ? 0 : 1) }
let lock = NSLock()
DispatchQueue.concurrentPerform(iterations: shape + 1) { n in
    let p = Process(), out = Pipe()
    p.executableURL = URL(fileURLWithPath: CommandLine.arguments[0]); p.arguments = [String(n)]
    p.standardOutput = out; p.standardError = FileHandle.nullDevice
    try! p.run()
    let text = String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
    p.waitUntilExit()
    if p.terminationReason == .uncaughtSignal || p.terminationStatus != 0 {
        lock.lock(); wrong += 1; print("shape \(n): \(p.terminationReason == .uncaughtSignal ? "crash" : "") \(text)", terminator: "\n"); lock.unlock()
    }
}
print("missing values: \(shape + 1) shapes, wrong: \(wrong)")
