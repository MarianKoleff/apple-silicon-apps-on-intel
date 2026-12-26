// Key paths to computed and stored properties: native code calls the app's getters and setters through entries made on demand.
import Foundation
struct P { var a = 1, b = 2.5; var s = "x"; var twice: Int { get { a * 2 } set { a = newValue / 2 } }; var up: String { s.uppercased() }
    subscript(i: Int) -> Int { get { a + i } set { a = newValue - i } } }
class C: NSObject { @objc dynamic var n = 3; var p = P(); var sum: Int { n + p.a } }
func all<T>(_ v: T, _ k: [PartialKeyPath<T>]) -> String { k.map { "\(v[keyPath: $0])" }.joined(separator: ",") }
func kp(_ i: Int) -> WritableKeyPath<P, Int> { i % 3 == 0 ? \.twice : i % 3 == 1 ? \.[i] : \.a }
var p = P(); let c = C()
print(all(p, [\.a, \.b, \.s, \.twice, \.up, \.[7], \.s.count, \.up.first]), all(c, [\.n, \.p, \.sum, \.p.twice, \.p.up]))
p[keyPath: \.twice] = 20; p[keyPath: \.[3]] = 9; c[keyPath: \.p.twice] = 8; print(p.a, c.p.a, c.sum)
var t = 0; for i in 0..<30000 { p[keyPath: kp(i)] += 1; t &+= p[keyPath: kp(i + 1)] }; print(t, p.a)
print([P(), p].map(\.twice), [c].map(\.sum), c.value(forKeyPath: "n") as Any)
var seen = [Int?](); let o = c.observe(\.n, options: [.new]) { _, ch in seen.append(ch.newValue) }; c.n = 9; c.n = 11; o.invalidate(); c.n = 12; print(seen)
