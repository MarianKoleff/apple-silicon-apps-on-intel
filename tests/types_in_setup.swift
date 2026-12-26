// Types that need each other while macOS is still setting them up: a class with a field of a type decided at run time
// (Date, URL), holding structures that hold the class again, optional twice.
import Foundation
struct Item { var node: Node??; var url: URL? }
struct Box<T> { var a: T; var when: Date }
class Node { var when = Date(); var item: Item?; var kids: [(Item??, Int)] = []; var box: Box<(Item?, Node??)>?; var next: Leaf?; init() {} }
final class Leaf: Node { var url: URL? = nil; var more: ContiguousArray<Box<Node??>?> = []; var pairs: [String: (Leaf??, Date)] = [:] }
@inline(never) func run() -> Int {
    var n = 0
    for k in 0..<200 {
        let a = Leaf(), b = Node()
        a.kids = [(.some(.some(Item(node: .some(nil), url: nil))), k), (.some(nil), 1), (nil, 2), (Item(node: b, url: nil), 3)]
        a.more = [Box(a: .some(nil), when: Date()), nil, Box(a: nil, when: Date()), Box(a: b, when: Date())]
        a.pairs = ["a": (nil, Date()), "b": (.some(nil), Date())]; a.box = Box(a: (nil, .some(nil)), when: Date())
        let c = a.kids + a.kids, d = a.more; a.kids.removeFirst(); a.more.append(nil); a.more.remove(at: 0)
        for (i, _) in c { switch i { case .none: n += 1; case .some(.none): n += 10; case .some(.some(let v)): if case .some(.none) = v.node { n += 100 } } }
        for x in d { if let x { switch x.a { case .none: n += 1000; case .some(.none): n += 10000; default: break } } }
        for (_, v) in a.pairs { if case .some(.none) = v.0 { n += 100000 } }
    }
    return n
}
print("types ok", run())
