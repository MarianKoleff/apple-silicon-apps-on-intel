// What an app's interface costs: SwiftUI and AppKit views laid out and drawn into a picture, without a window; text, JSON, dictionaries.
// swiftc -O -target arm64-apple-macosx14.0 interface.swift -o interface   (and x86_64 for the Intel numbers); then build/kit/bin/hao ./interface
// Milliseconds per round, the median of the rounds; the first round apart. Compare versions on the same Mac, in turn.
import SwiftUI
import AppKit
struct Message: Identifiable, Codable, Hashable { var id: Int; var who: String; var text: String; var stars: [Int] }
struct Row: View {
    let m: Message; let dark: Bool
    var body: some View {
        HStack(alignment: .top, spacing: 8) {
            Circle().fill(dark ? Color.blue : Color.green).frame(width: 24, height: 24)
            VStack(alignment: .leading) {
                Text(m.who).font(.headline)
                Text(m.text).font(.body).lineLimit(3).foregroundStyle(.secondary)
                HStack { ForEach(m.stars, id: \.self) { Image(systemName: $0 % 2 == 0 ? "star" : "star.fill") } }
            }
            Spacer()
        }.padding(6).background(RoundedRectangle(cornerRadius: 8).fill(.quaternary))
    }
}
final class Cell: NSView {
    let a = NSTextField(labelWithString: "a"), b = NSButton(title: "Open", target: nil, action: nil)
    init(_ s: String) {
        super.init(frame: .zero); a.stringValue = s
        for v in [a, b] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v) }
        NSLayoutConstraint.activate([a.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8), a.centerYAnchor.constraint(equalTo: centerYAnchor), b.leadingAnchor.constraint(greaterThanOrEqualTo: a.trailingAnchor, constant: 8), b.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -8), b.centerYAnchor.constraint(equalTo: centerYAnchor), heightAnchor.constraint(equalToConstant: 28)])
    }
    required init?(coder: NSCoder) { nil }
}
@MainActor func swiftui(_ k: Int) -> Int {
    let all = (0..<30).map { Message(id: $0, who: "Person \($0 + k)", text: String(repeating: "word \($0 * k) ", count: 12), stars: Array(0..<($0 % 5))) }
    let v = NSHostingView(rootView: VStack(spacing: 4) { ForEach(all) { Row(m: $0, dark: k % 2 == 0) } }.frame(width: 420))
    v.frame = NSRect(x: 0, y: 0, width: 420, height: 2400); v.layoutSubtreeIfNeeded()
    let r = v.bitmapImageRepForCachingDisplay(in: v.bounds)!; v.cacheDisplay(in: v.bounds, to: r); return r.pixelsWide
}
@MainActor func appkit(_ k: Int) -> Int {
    let s = NSStackView(views: (0..<40).map { Cell("Line \($0 * k)") }); s.orientation = .vertical; s.frame = NSRect(x: 0, y: 0, width: 400, height: 1400)
    s.layoutSubtreeIfNeeded(); let r = s.bitmapImageRepForCachingDisplay(in: s.bounds)!; s.cacheDisplay(in: s.bounds, to: r); return r.pixelsWide
}
@MainActor func data(_ k: Int) -> Int {
    let all = (0..<400).map { Message(id: $0, who: "Person \($0)", text: "text \($0 * k)", stars: [1, 2, $0]) }
    let j = try! JSONEncoder().encode(all), b = try! JSONDecoder().decode([Message].self, from: j)
    var d: [String: [Message]] = [:]; for m in b { d[String(m.text.suffix(2)), default: []].append(m) }
    let n = NSMutableDictionary(); for (a, c) in d.sorted(by: { $0.key < $1.key }) { n[a] = c.count as NSNumber }
    return Set(b).count + n.count
}
@MainActor func measure(_ n: String, _ f: (Int) -> Int) {
    var t: [Double] = []; for k in 0..<13 { let a = DispatchTime.now().uptimeNanoseconds; autoreleasepool { _ = f(k + 1) }; t.append(Double(DispatchTime.now().uptimeNanoseconds - a) / 1e6) }
    let first = t.removeFirst(); t.sort(); print(n.padding(toLength: 12, withPad: " ", startingAt: 0), String(format: "%8.1f  first %8.1f", t[t.count / 2], first))
}
@main struct Main { @MainActor static func main() { _ = NSApplication.shared; measure("SwiftUI", swiftui); measure("AppKit", appkit); measure("data", data) } }
