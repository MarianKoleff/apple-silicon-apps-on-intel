// "Nothing" around an app's own generic enum with one case that holds data and others that do not, kept and handed on by
// shared (generic) code. A scroll position: enum Position<ID> { case at(id: ID, offset: CGFloat); case bottom }
import Foundation
enum Position<ID> { case at(id: ID, offset: CGFloat); case bottom }
enum Lone<A> { case one(A); case none1; case none2 }
enum Turned<A> { case at(offset: CGFloat, id: A); case bottom }
struct Pair<A> { var a: A; var n: Int }
enum Held<A> { case pair(Pair<A>); case empty }
final class Keeper<T> {
    var value: T; let hand: (T) -> Int
    init(_ v: T, _ h: @escaping (T) -> Int) { value = v; hand = h }
    @inline(never) func give() -> Int { let c = value; return hand(c) }
    @inline(never) func later() async -> Int { let c = value; let h = hand; return await Task { @MainActor in h(c) }.value }
}
@inline(never) func wrap<T>(_ v: T?, _ on: Bool) -> T?? { on ? .some(v) : nil }
@inline(never) func none<T>(_ t: T.Type) -> T? { nil }
@inline(never) func depth<T>(_ v: T???) -> Int { switch v { case .none: 3; case .some(.none): 2; case .some(.some(.none)): 1; default: 0 } }
@inline(never) func see(_ p: Position<String>) -> Int { if case .at(let i, let o) = p { return i.count * 10 + Int(o) } else { return 5 } }
@inline(never) func see(_ p: Position<NSObject>) -> Int { if case .at(let i, let o) = p { return i.hash == 0 ? 0 : Int(o) } else { return 5 } }
@inline(never) func see(_ p: Turned<String>) -> Int { if case .at(let o, let i) = p { return i.count * 10 + Int(o) } else { return 5 } }
@inline(never) func see(_ p: Lone<String>) -> Int { switch p { case .one(let s): s.count; case .none1: 5; case .none2: 6 } }
@inline(never) func see(_ p: Held<String>) -> Int { if case .pair(let q) = p { return q.a.count + q.n } else { return 5 } }
var line: [String] = []
@inline(never) func run<E>(_ name: String, _ full: E, _ empty: E, _ see: @escaping (E) -> Int, _ see1: @escaping (E?) -> Int, _ see2: @escaping (E??) -> Int) async {
    var r: [Int] = []
    for v in [full, empty] { r.append(Keeper(v, see).give()) }
    for v in [E?.some(full), .some(empty), nil, none(E.self)] { let k = Keeper(v, see1); r.append(k.give()); r.append(await k.later()) }
    for v in [E??.some(full), .some(empty), .some(nil), nil, wrap(none(E.self), true), wrap(none(E.self), false)] { let k = Keeper(v, see2); r.append(k.give()); r.append(await k.later()) }
    r += [depth(E???.some(.some(full))), depth(E???.some(.some(nil))), depth(E???.some(nil)), depth(E???.none)]
    let l = [E?.some(full), nil, .some(empty)], m = l + l; r.append(m.filter { $0 == nil }.count)
    line.append(name + " " + r.map(String.init).joined(separator: ","))
}
let long = String(repeating: "abcdefgh", count: 3) + "\(CommandLine.arguments.count)"
let which = CommandLine.arguments.count > 1 ? Int(CommandLine.arguments[1])! : -1
if which < 0 || which == 0 { await run("position", Position.at(id: long, offset: 2), .bottom, { see($0) }, { $0.map { see($0) } ?? 7 }, { switch $0 { case .none: 9; case .some(.none): 8; case .some(.some(let p)): see(p) } }) }
if which < 0 || which == 1 { await run("object", Position.at(id: NSObject(), offset: 2), .bottom, { see($0) }, { $0.map { see($0) } ?? 7 }, { switch $0 { case .none: 9; case .some(.none): 8; case .some(.some(let p)): see(p) } }) }
if which < 0 || which == 2 { await run("turned", Turned.at(offset: 2, id: long), .bottom, { see($0) }, { $0.map { see($0) } ?? 7 }, { switch $0 { case .none: 9; case .some(.none): 8; case .some(.some(let p)): see(p) } }) }
if which < 0 || which == 3 { await run("lone", Lone.one(long), .none2, { see($0) }, { $0.map { see($0) } ?? 7 }, { switch $0 { case .none: 9; case .some(.none): 8; case .some(.some(let p)): see(p) } }) }
if which < 0 || which == 4 { await run("held", Held.pair(Pair(a: long, n: 1)), .empty, { see($0) }, { $0.map { see($0) } ?? 7 }, { switch $0 { case .none: 9; case .some(.none): 8; case .some(.some(let p)): see(p) } }) }
// The end of a loop over values that are optional themselves: IndexingIterator<[T]>.next() gives T?, nil after the last one.
@inline(never) func walk<T>(_ name: String, _ list: [T], _ see: (T) -> String) { var i = list.makeIterator(), n = 0, r = ""; while let v = i.next(), n < 20 { r += see(v) + " "; n += 1 }; line.append("\(name) \(n) \(r)") }
walk("one", [long, nil] as [String?]) { $0 == nil ? "n" : "s" }
walk("two", [long, .some(nil), nil] as [String??]) { $0 == nil ? "N" : $0! == nil ? "n" : "s" }
walk("objects", [NSObject(), .some(nil), nil] as [NSObject??]) { $0 == nil ? "N" : $0! == nil ? "n" : "o" }
var n = 0; for v in [long, .some(nil), nil] as [String??] { n += v == nil ? 100 : 1; if n > 500 { break } }; line.append("loop \(n)")
print(line.joined(separator: "\n"))
