// Long asynchronous loops that never have to wait. Swift's async functions end by jumping to the next one, so such a loop needs
// no stack; each jump between the app and macOS used to keep some (the pieces of a sound: 190 were too many).
import Foundation

let n = 4000
struct Count: AsyncSequence, AsyncIteratorProtocol {          // next(isolation:) is macOS's default, which calls next()
    typealias Element = Int
    var at = 0, end: Int
    init(_ end: Int) { self.end = end }
    mutating func next() async throws -> Int? { at += 1; return at <= end ? at : nil }
    func makeAsyncIterator() -> Count { self }
}
struct Words: AsyncSequence, AsyncIteratorProtocol {          // a result in memory, and an error at the end
    struct End: Error {}
    var at = 0
    mutating func next(isolation: isolated (any Actor)?) async throws(End) -> (String, Data)? {
        at += 1
        if at > n { throw End() }
        return ("\(at)", Data([1, 2, 3]))
    }
    func makeAsyncIterator() -> Words { self }
}
@_optimize(none) func sum<S: AsyncSequence>(_ s: S) async throws -> Int where S.Element == Int {
    var r = 0
    for try await x in s { r += x }
    return r
}
@_optimize(none) func length<S: AsyncSequence>(_ s: S) async -> Int where S.Element == (String, Data) {
    var r = 0
    do { for try await (a, d) in s { r += a.count + d.count } } catch { r += error is Words.End ? 1_000_000 : 0 }
    return r
}
protocol Work { func many(_ a: Int, _ b: Int, _ c: Int, _ d: Int, _ e: Int, _ f: Int, _ g: Int, _ h: Int, _ i: Int, _ j: Double) async -> Int }
actor Worker: Work { func many(_ a: Int, _ b: Int, _ c: Int, _ d: Int, _ e: Int, _ f: Int, _ g: Int, _ h: Int, _ i: Int, _ j: Double) async -> Int { a + b * 2 + c * 3 + d + e + f + g + h * 5 + i * 7 + Int(j) } }

func run(_ name: String, _ f: () async throws -> Int) async {
    if CommandLine.arguments.count > 1 && !CommandLine.arguments.contains(name) { return }
    do { print(name, try await f()) } catch { print(name, "error", error) }
}
await Task.detached {
    await run("own") { try await sum(Count(n)) }
    await run("mapped") { try await sum(Count(n).map { $0 * 2 }.filter { $0 % 3 == 0 }.prefix(100_000)) }
    await run("compact") { try await sum(Count(n).compactMap { $0 % 2 == 0 ? $0 : nil }.dropFirst(5)) }
    await run("reduce") { try await Count(n).reduce(0) { $0 + $1 } }
    await run("contains") { try await Count(n).contains(-1) ? 1 : 0 }
    await run("words") { await length(Words()) }
    await run("stream") {
        let (s, c) = AsyncStream<Int>.makeStream(); for k in 0..<n { c.yield(k) }; c.finish()
        return try await sum(s)
    }
    await run("throwing") {
        let (s, c) = AsyncThrowingStream<Int, Error>.makeStream(); for k in 0..<n { c.yield(k) }; c.finish()
        return try await sum(s.map { $0 + 1 })
    }
    await run("continuations") { var r = 0; for k in 0..<n { r += await withCheckedContinuation { $0.resume(returning: k) } }; return r }
    await run("unsafe") { var r = 0; for k in 0..<n { r += try await withUnsafeThrowingContinuation { $0.resume(returning: k) } }; return r }
    await run("finished") { let t = Task { 3 }; _ = await t.value; var r = 0; for _ in 0..<n { r += await t.value }; return r }
    await run("failable") { let t = Task { () throws -> String in "abc" }; _ = try await t.value; var r = 0; for _ in 0..<n { r += try await t.value.count }; return r }
    await run("group") { await withTaskGroup(of: Int.self) { g in for k in 0..<n { g.addTask { k } }; try? await Task.sleep(nanoseconds: 50_000_000); var r = 0; for await x in g { r += x }; return r } }
    await run("actor") { let w: any Work = Worker(); var r = 0; for k in 0..<n { r &+= await w.many(k, 1, 2, 3, 4, 5, 6, k, 8, 9.5) }; return r }
    await run("main") { var r = 0; for k in 0..<n { r += await MainActor.run { k } }; return r }
    await run("session") {                                     // three words of result
        let u = URL(fileURLWithPath: "/usr/share/dict/propernames"); var r = 0
        for _ in 0..<50 { let (d, a) = try await URLSession.shared.data(from: u); r += d.count + (a.url == u ? 1 : 0) }
        return r
    }
    await run("lines") { var r = 0; for try await l in URL(fileURLWithPath: "/usr/share/dict/web2a").lines { r += l.count; if r > 200_000 { break } }; return r }
}.value
