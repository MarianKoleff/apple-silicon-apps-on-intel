// Values that may be missing twice over, read by a system function with its own type parameter:
// KeyedDecodingContainer.decodeIfPresent. Its "missing" is 2 on Intel and 1 on Apple silicon.
import Foundation

final class Box: Codable, Equatable {
    let n: Int
    init(_ n: Int) { self.n = n }
    static func == (a: Box, b: Box) -> Bool { a.n == b.n }
}

// The value inside a generic type of the app: a property wrapper that supplies a default
protocol DefaultSource { associatedtype Value: Decodable; static var defaultValue: Value { get } }
enum Default {
    @propertyWrapper struct Wrapper<Source: DefaultSource>: Decodable {
        var wrappedValue = Source.defaultValue
        init() {}
        init(from d: Decoder) throws { wrappedValue = try d.singleValueContainer().decode(Source.Value.self) }
    }
    enum Nothing<T: Decodable>: DefaultSource { static var defaultValue: T? { nil } }
    enum False: DefaultSource { static var defaultValue: Bool { false } }
}
extension KeyedDecodingContainer {
    func decode<T>(_ type: Default.Wrapper<T>.Type, forKey key: Key) throws -> Default.Wrapper<T> {
        try decodeIfPresent(type, forKey: key) ?? .init()
    }
}
struct Wrapped: Decodable {
    let name: String
    @Default.Wrapper<Default.False> var flag: Bool
    @Default.Wrapper<Default.Nothing<String>> var note: String?
    @Default.Wrapper<Default.Nothing<[Int]>> var list: [Int]?
    @Default.Wrapper<Default.Nothing<Box>> var box: Box?
}

struct Item: Decodable {
    enum Keys: String, CodingKey { case name, note, list, box, flag }
    let name: String, note: String?, list: [Int]?, box: Box?, flag: Bool?
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: Keys.self)
        name = try c.decode(String.self, forKey: .name)
        flag = try c.decodeIfPresent(Bool?.self, forKey: .flag) ?? nil
        note = try c.decodeIfPresent(String?.self, forKey: .note) ?? nil
        list = try c.decodeIfPresent([Int]?.self, forKey: .list) ?? nil
        box = try c.decodeIfPresent(Box?.self, forKey: .box) ?? nil
    }
}

let text = "a note long enough to need its own object"
let json = """
[{"name":"none"},
 {"name":"null","note":null,"list":null,"box":null,"flag":null},
 {"name":"all","note":"\(text)","list":[1,2,3],"box":{"n":7},"flag":true}]
"""
let json2 = json.replacingOccurrences(of: ",\"flag\":null", with: "")
func good(_ v: [(String?, [Int]?, Box?, Bool?)], _ missing: Bool?) -> Bool {
    v.count == 3 && v[0].0 == nil && v[0].1 == nil && v[0].2 == nil && v[0].3 == missing
        && v[1].0 == nil && v[1].1 == nil && v[1].2 == nil && v[1].3 == missing
        && v[2].0 == text && v[2].1 == [1, 2, 3] && v[2].2 == Box(7) && v[2].3 == true
}
var plain = true, wrapped = true
for _ in 0..<200 {
    let items = try JSONDecoder().decode([Item].self, from: Data(json.utf8))
    plain = plain && good(items.map { ($0.note, $0.list, $0.box, $0.flag) }, nil)
}
print(plain ? "plain ok" : "plain WRONG")
for _ in 0..<200 {
    let items = try JSONDecoder().decode([Wrapped].self, from: Data(json2.utf8))
    wrapped = wrapped && good(items.map { ($0.note, $0.list, $0.box, $0.flag) }, false)
}
print(wrapped ? "wrapped ok" : "wrapped WRONG")
