// The last value ("no more") of asynchronous sequences whose elements are optional objects. Its encoding differs between
// arm64 and x86_64; read wrongly, the end looks like an object at address 2 and the program stops.
import Foundation
import Combine
final class Box { let n: Int; init(_ n: Int) { self.n = n } }
@inline(never) func show<T>(_ name: String, _ v: T??) { print(name, v == nil ? "end" : v! == nil ? "nil" : "value") }
@main struct Main {
    @MainActor static func objects() async {
        let s = PassthroughSubject<NSObject?, Never>()
        let t = Task { @MainActor in try? await Task.sleep(nanoseconds: 100_000_000); s.send(NSObject()); try? await Task.sleep(nanoseconds: 20_000_000); s.send(nil); try? await Task.sleep(nanoseconds: 20_000_000); s.send(completion: .finished) }
        for await v in s.values { print("objects", v == nil ? "nil" : "value") }
        print("objects end"); await t.value
    }
    @MainActor static func iterator() async {
        let s = CurrentValueSubject<Box?, Never>(Box(1)); var i = s.values.makeAsyncIterator()
        show("iterator", await i.next()); s.send(nil); show("iterator", await i.next()); s.send(completion: .finished); show("iterator", await i.next())
    }
    @MainActor static func throwing() async throws {
        let s = CurrentValueSubject<NSObject?, Error>(nil); var i = s.values.makeAsyncIterator()
        show("throwing", try await i.next()); s.send(completion: .finished); show("throwing", try await i.next())
    }
    @MainActor static func isolated() async {
        if #available(macOS 15.0, *) {
            let s = CurrentValueSubject<NSObject?, Never>(NSObject()); var i = s.values.makeAsyncIterator()
            show("isolated", await i.next(isolation: MainActor.shared)); s.send(completion: .finished); show("isolated", await i.next(isolation: MainActor.shared))
        }
    }
    @MainActor static func streams() async {
        let s = AsyncStream<NSObject?> { c in c.yield(NSObject()); c.yield(nil); c.finish() }; var i = s.makeAsyncIterator()
        for _ in 0..<3 { show("stream", await i.next()) }
        var m = s.map { $0 }.makeAsyncIterator(); show("map", await m.next())
        var f = AsyncStream<NSObject?> { c in c.yield(nil); c.finish() }.filter { _ in true }.makeAsyncIterator(); show("filter", await f.next()); show("filter", await f.next())
    }
    static func main() async throws {
        setvbuf(stdout, nil, _IOLBF, 0)
        let only = CommandLine.arguments.dropFirst().first
        if only == nil || only == "streams" { await streams() }
        if only == nil || only == "isolated" { await isolated() }
        if only == nil || only == "throwing" { try await throwing() }
        if only == nil || only == "iterator" { await iterator() }
        if only == nil || only == "objects" { await objects() }
        print("done")
    }
}
