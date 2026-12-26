// "Nothing" of an app's own generic enum (enum_optionals.swift) and of String??, handed through macOS's own generic code:
// Combine, SwiftUI, asynchronous sequences, tasks, collections, locks.
import Foundation
import Combine
import SwiftUI
import os
enum Position<ID> { case at(id: ID, offset: CGFloat); case bottom }
extension Position: Equatable where ID: Equatable {}
extension Position: Hashable where ID: Hashable {}
typealias P = Position<String>
let long = String(repeating: "abcdefgh", count: 3) + "\(CommandLine.arguments.count)"
@inline(never) func see(_ v: P?) -> String { switch v { case .none: "n"; case .some(.bottom): "b"; case .some(.at(let i, let o)): "\(i.count):\(Int(o))" } }
@inline(never) func see2(_ v: P??) -> String { if let v { see(v) } else { "N" } }
let values: [P?] = [.at(id: long, offset: 2), nil, .bottom, nil]
final class Model: ObservableObject { @Published var p: P? = nil; var q: P? = nil }
final class Pusher<T> { let f: (T) -> Void; init(_ f: @escaping (T) -> Void) { self.f = f }
    @inline(never) func push(_ v: T) async { let f = self.f; await Task { @MainActor [weak self] in _ = self; f(v) }.value } }
struct Key: EnvironmentKey { static let defaultValue: P? = nil }
extension EnvironmentValues { var p: P? { get { self[Key.self] } set { self[Key.self] = newValue } } }
struct Pref: PreferenceKey { static var defaultValue: P? { nil }; static func reduce(value: inout P?, nextValue: () -> P?) { value = nextValue() ?? value } }
var out = ""
func subject() { let s = PassthroughSubject<P?, Never>(); let c = s.sink { out += see($0) + " " }; for v in values { s.send(v) }; c.cancel() }
func current() { let s = CurrentValueSubject<P?, Never>(nil); let c = s.removeDuplicates().map { $0 }.sink { out += see($0) + " " }; for v in values { s.value = v; out += see(s.value) + " " }; c.cancel() }
func published() { let m = Model(); let c = m.$p.sink { out += see($0) + " " }; for v in values { m.p = v; out += see(m.p) + " " }; c.cancel() }
func stream() async { let (s, k) = AsyncStream.makeStream(of: P?.self); for v in values { k.yield(v) }; k.finish(); for await v in s { out += see(v) + " " } }
func throwing() async { let s = AsyncThrowingStream<P?, Error> { k in for v in values { k.yield(v) }; k.finish() }; var i = s.makeAsyncIterator(); while let v = try? await i.next() { out += see(v) + " " } }
func pusher() async { let k = Pusher<P?> { out += see($0) + " " }; for v in values { await k.push(v) } }
func state() { for v in values { let s = State(initialValue: v); out += see(s.wrappedValue) + " "; let b = Binding<P?>(get: { v }, set: { out += "s" + see($0) + " " }); out += see(b.wrappedValue) + " "; b.wrappedValue = v; let c = Binding.constant(v); out += see(c.wrappedValue) + " " } }
func environment() { var e = EnvironmentValues(); out += see(e.p) + " "; for v in values { e.p = v; out += see(e.p) + " " } }
func lists() { let a = values + values; out += see2(a.first) + see2(a.last) + see2([P?]().first) + " "; for v in a.reversed() { out += see(v) + " " }; let d = Dictionary(uniqueKeysWithValues: a.enumerated().map { ($0.offset, $0.element) }); for i in 0..<9 { out += see2(d[i]) + " " }; var b = a; out += see2(b.popLast()) + " "; b.removeAll { $0 == nil }; out += "\(b.count) \(a.firstIndex(of: nil) ?? -1) \(Set(a).count) "; out += see2(a.first { $0 == .bottom }) + see2(a.first { $0 == .at(id: "", offset: 0) }) + see2(a.max { see($0) < see($1) }) }
func kvo() { let m = Model(); let g: (ReferenceWritableKeyPath<Model, P?>) -> Void = { k in for v in values { m[keyPath: k] = v; out += see(m[keyPath: k]) + " " } }; g(\.q) }
func continuation() async { for v in values { let r: P? = await withCheckedContinuation { c in DispatchQueue.main.async { c.resume(returning: v) } }; out += see(r) + " "; let u: P? = await withUnsafeContinuation { c in c.resume(returning: v) }; out += see(u) + " "; let m = await MainActor.run { v }; out += see(m) + " " } }
func groups() async { for v in values { let r = await withTaskGroup(of: P?.self) { g -> String in g.addTask { v }; var s = ""; while let x = await g.next() { s += see(x) }; s += see2(await g.next()); return s }; out += r + " " } ; let t = Task { () -> P? in nil }; out += see(await t.value) }
func debounce() async { let s = PassthroughSubject<P?, Never>(); let c = s.debounce(for: .milliseconds(5), scheduler: RunLoop.main).sink { out += see($0) + " " }; for v in values { s.send(v); try? await Task.sleep(nanoseconds: 60_000_000) }; c.cancel() }
@available(macOS 14, *) func observed() { let l = OSAllocatedUnfairLock<P?>(uncheckedState: nil); for v in values { l.withLockUnchecked { $0 = v }; out += see(l.withLockUnchecked { $0 }) + " " } }
func plain() { let s = CurrentValueSubject<String??, Never>(.some(nil)); var n = 0; let c = s.removeDuplicates().sink { out += $0 == nil ? "N " : $0! == nil ? "n " : "\($0!!.count) "; n += 1 }; for v in [long, .some(nil), .some(nil), nil, long, .some(nil)] as [String??] { s.value = v }; out += "\(n)"; c.cancel() }
func pref() { var v = Pref.defaultValue; for x in values { Pref.reduce(value: &v) { x }; out += see(v) + " " } }
let all: [(String, () async -> Void)] = [("subject", { subject() }), ("current", { current() }), ("published", { published() }), ("stream", stream), ("throwing", throwing), ("pusher", pusher), ("state", { state() }), ("environment", { environment() }), ("lists", { lists() }), ("kvo", { kvo() }), ("continuation", continuation), ("groups", groups), ("debounce", debounce), ("lock", { if #available(macOS 14, *) { observed() } }), ("pref", { pref() }), ("plain", { plain() })]
for (name, test) in all { out = ""; await test(); print(name, out) }
