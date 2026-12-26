// App Update Saver: puts the new version of a converted app into the Downloads folder, ready to be converted.
//
// A converted app cannot update itself: the new version is made for Apple silicon. Two places start this program:
//   App Update Saver sparkle  APP       converter/autoupdate.c, when Sparkle wants to install an update. The full version is taken
//                                       from the maker's update feed (what Sparkle downloaded is often only a patch).
//   App Update Saver unpacked APP NEW   runtime/src/app_update.c, with a copy of the version Squirrel (Electron) unpacked.
// Only a version newer than APP is kept, and only if it comes from the same maker: Sparkle's by the maker's EdDSA key in APP,
// Squirrel's by a valid signature of the maker's team. The file is marked as downloaded, so macOS checks it again before
// the conversion. Each version is saved once; an older file saved here goes to the Trash. A panel in the corner shows the work,
// and reminds of a file that is there already.
// Options before the word, for tests: --quiet (no window, prints the result), --support FOLDER, --downloads FOLDER,
// --trash FOLDER.
import AppKit
import CryptoKit
import Security

struct Problem: Error { let text: String; init(_ t: String) { text = t } }

var quiet = false
var support = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support/Intel-Hao-Xcode27")
var downloads = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Downloads")
var trash: URL?          // tests only; otherwise the Trash
let files = FileManager.default
var updates: URL { support.appendingPathComponent("updates") }

func log(_ text: String) {
    if quiet { print(text) }
    let f = updates.appendingPathComponent("log.txt")
    let line = Data("\(ISO8601DateFormatter().string(from: Date())) \(text)\n".utf8)
    if let size = try? f.resourceValues(forKeys: [.fileSizeKey]).fileSize, size > 200_000 { try? files.removeItem(at: f) }
    if let h = try? FileHandle(forWritingTo: f) { h.seekToEndOfFile(); h.write(line); try? h.close() } else { try? line.write(to: f) }
}

/// 1.10 is newer than 1.9
func newer(_ a: String, than b: String) -> Bool { a.compare(b, options: .numeric) == .orderedDescending }

struct ConvertedApp {
    let url: URL, id: String, version: String, build: String, info: [String: Any]
    var name: String { url.deletingPathExtension().lastPathComponent }

    init(_ url: URL) throws {
        guard let data = try? Data(contentsOf: url.appendingPathComponent("Contents/Info.plist")),
              let d = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
              let id = d["CFBundleIdentifier"] as? String, let build = d["CFBundleVersion"] as? String else { throw Problem("not an app: \(url.path)") }
        self.url = url; self.id = id; self.build = build; info = d
        version = d["CFBundleShortVersionString"] as? String ?? build
    }

    /// Of a converted app: the maker's ARM part. Its place in the file is in the table at the start, or right behind an empty entry (seal.py)
    var armOffset: UInt64? {
        guard let exe = info["CFBundleExecutable"] as? String, let h = try? FileHandle(forReadingFrom: url.appendingPathComponent("Contents/MacOS/\(exe)")),
              let d = try? h.read(upToCount: 108), d.count == 108 else { return nil }
        func word(_ at: Int) -> UInt32 { d[at..<at + 4].reduce(0) { $0 << 8 | UInt32($1) } }
        guard word(0) == 0xCAFEBABE else { return nil }
        return stride(from: 8, to: 108, by: 20).first { word($0) == 0x0100000C }.map { UInt64(word($0 + 8)) }
    }
}

// MARK: who signed it

/// The team named in the signature of the installed app's ARM part. Its Info.plist has a setting more than the maker's
/// (launch-info.py), so macOS can no longer confirm that signature; like Sparkle's key, it is taken from the installed app as it is.
func team(ofInstalled app: ConvertedApp) -> String? {
    var code: SecStaticCode?
    guard let at = app.armOffset, SecStaticCodeCreateWithPathAndAttributes(app.url as CFURL, [], [kSecCodeAttributeUniversalFileOffset: at] as CFDictionary, &code) == errSecSuccess,
          let code else { return nil }
    return named(code)
}

/// The team of a new version whose signature is valid in every part and was issued by Apple to a developer
func team(ofNew url: URL) -> String? {
    var code: SecStaticCode?, requirement: SecRequirement?
    let all = SecCSFlags(rawValue: kSecCSStrictValidate | kSecCSCheckNestedCode | kSecCSCheckAllArchitectures)
    guard SecStaticCodeCreateWithPath(url as CFURL, [], &code) == errSecSuccess, let code,
          SecRequirementCreateWithString("anchor apple generic" as CFString, [], &requirement) == errSecSuccess, let requirement,
          SecStaticCodeCheckValidity(code, all, requirement) == errSecSuccess else { return nil }
    return named(code)
}

private func named(_ code: SecStaticCode) -> String? {
    var info: CFDictionary?
    guard SecCodeCopySigningInformation(code, SecCSFlags(rawValue: kSecCSSigningInformation), &info) == errSecSuccess else { return nil }
    return (info as? [CFString: Any])?[kSecCodeInfoTeamIdentifier] as? String
}

// MARK: Sparkle

struct Offer { var build = "", version = "", address = "", signature = "", length: Int64 = 0, minimum = "", maximum = "", channel = "", system = "" }

/// The versions in an update feed, without the patches
final class Feed: NSObject, XMLParserDelegate {
    var offers: [Offer] = []
    private var now: Offer?, inDeltas = false, text = ""
    private func plain(_ name: String) -> String { String(name.split(separator: ":").last ?? "") }

    func parser(_ p: XMLParser, didStartElement name: String, namespaceURI: String?, qualifiedName: String?, attributes a: [String: String]) {
        text = ""
        switch plain(name) {
        case "item": now = Offer()
        case "deltas": inDeltas = true
        case "enclosure" where !inDeltas && a["sparkle:deltaFrom"] == nil:
            guard now != nil, now!.address.isEmpty else { return }
            now!.address = a["url"] ?? ""; now!.signature = a["sparkle:edSignature"] ?? ""; now!.length = Int64(a["length"] ?? "") ?? 0
            now!.system = a["sparkle:os"] ?? ""
            if let v = a["sparkle:version"] { now!.build = v }
            if let v = a["sparkle:shortVersionString"] { now!.version = v }
        default: break
        }
    }
    func parser(_ p: XMLParser, foundCharacters s: String) { text += s }
    func parser(_ p: XMLParser, didEndElement name: String, namespaceURI: String?, qualifiedName: String?) {
        let t = text.trimmingCharacters(in: .whitespacesAndNewlines)
        switch plain(name) {
        case "deltas": inDeltas = false
        case "version" where !t.isEmpty: now?.build = t
        case "shortVersionString" where !t.isEmpty: now?.version = t
        case "minimumSystemVersion": now?.minimum = t
        case "maximumSystemVersion": now?.maximum = t
        case "channel" where name != "channel": now?.channel = t
        case "item": if let n = now { offers.append(n) }; now = nil
        default: break
        }
        text = ""
    }

    /// The newest one for this Mac that everybody gets
    static func best(_ data: Data, after build: String) -> Offer? {
        let feed = Feed(), p = XMLParser(data: data)
        p.delegate = feed; p.shouldResolveExternalEntities = false; p.parse()
        let v = ProcessInfo.processInfo.operatingSystemVersion, mac = "\(v.majorVersion).\(v.minorVersion).\(v.patchVersion)"
        return feed.offers.filter {
            !$0.address.isEmpty && !$0.build.isEmpty && $0.channel.isEmpty && ($0.system.isEmpty || $0.system == "macos") && newer($0.build, than: build)
                && ($0.minimum.isEmpty || !newer($0.minimum, than: mac)) && ($0.maximum.isEmpty || !newer(mac, than: $0.maximum))
        }.max { newer($1.build, than: $0.build) }
    }
}

func allowed(_ address: String) throws -> URL {
    guard let u = URL(string: address), let host = u.host, u.scheme == "https" || (u.scheme == "http" && host == "127.0.0.1") else { throw Problem("not a safe address: \(address)") }
    return u
}

func fetch(_ url: URL, to place: URL?) throws -> Data {
    let done = DispatchSemaphore(value: 0)
    var result: Result<Data, Error> = .failure(Problem("no answer"))
    let how = URLSessionConfiguration.ephemeral
    how.timeoutIntervalForRequest = 60; how.timeoutIntervalForResource = 6 * 3600
    let session = URLSession(configuration: how)
    func ok(_ r: URLResponse?) -> Bool { (r as? HTTPURLResponse).map { $0.statusCode == 200 } ?? false }
    if let place {
        session.downloadTask(with: url) { at, r, e in
            defer { done.signal() }
            guard let at, ok(r) else { result = .failure(e ?? Problem("the server refused")); return }
            result = Result { try? files.removeItem(at: place); try files.moveItem(at: at, to: place); return Data() }
        }.resume()
    } else {
        session.dataTask(with: url) { d, r, e in
            defer { done.signal() }
            if let d, ok(r) { result = .success(d) } else { result = .failure(e ?? Problem("the server refused")) }
        }.resume()
    }
    done.wait()
    return try result.get()
}

struct New { let file: URL, name: String, version: String, build: String; var before = false }   // before: file is the one saved earlier

func fromFeed(_ app: ConvertedApp, work: URL) throws -> New? {
    guard let address = app.info["SUFeedURL"] as? String else { throw Problem("\(app.name) names no update feed") }
    guard let text = app.info["SUPublicEDKey"] as? String, let raw = Data(base64Encoded: text),
          let key = try? Curve25519.Signing.PublicKey(rawRepresentation: raw) else { throw Problem("\(app.name) has no key to check updates with") }
    guard let offer = Feed.best(try fetch(try allowed(address), to: nil), after: app.build) else { log("\(app.name) \(app.build): nothing newer"); return nil }
    let version = offer.version.isEmpty ? offer.build : offer.version
    if let s = saved(app), s.build == offer.build { log("\(app.name) \(version): saved before"); return again(s, version) }
    let from = try allowed(offer.address)
    let name = from.lastPathComponent
    guard !name.isEmpty, !name.hasPrefix("."), !name.contains("/"), [".zip", ".dmg", ".tar.gz", ".tgz", ".tar.xz", ".tar.bz2", ".tbz"].contains(where: name.lowercased().hasSuffix) else {
        throw Problem("\(app.name) \(version) comes as a kind of file that cannot be converted: \(name)") }
    guard let signature = Data(base64Encoded: offer.signature), !signature.isEmpty else { throw Problem("\(app.name) \(version) is not signed in the feed") }
    if let free = try? updates.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage, free < offer.length + 2_000_000_000 {
        throw Problem("not enough free disk space for \(app.name) \(version)") }
    log("\(app.name) \(version): downloading \(name)")
    Corner.show(app, "\(app.name) \(version) is being downloaded", "The full version\(offer.length > 0 ? ", " + ByteCountFormatter.string(fromByteCount: offer.length, countStyle: .file) : ""). A window follows. You can quit \(app.name) meanwhile.")
    let file = work.appendingPathComponent("download")
    _ = try fetch(from, to: file)
    guard key.isValidSignature(signature, for: try Data(contentsOf: file, options: .alwaysMapped)) else { throw Problem("\(app.name) \(version): the file is not the one its maker signed") }
    return New(file: file, name: name, version: version, build: offer.build)
}

// MARK: Squirrel

func fromUnpacked(_ app: ConvertedApp, _ url: URL, work: URL) throws -> New? {
    let new = try ConvertedApp(url)
    guard new.id == app.id else { throw Problem("another app: \(new.id)") }
    guard newer(new.version, than: app.version) || (new.version == app.version && newer(new.build, than: app.build)) else { log("\(app.name) \(new.version): not newer"); return nil }
    if let s = saved(app), s.build == new.build, let g = again(s, new.version) { log("\(app.name) \(new.version): saved before"); return g }   // removed: once more, it is at hand
    Corner.show(app, "\(app.name) \(new.version) is being saved", "This takes about half a minute. A window follows. You can quit \(app.name) meanwhile.")
    guard let maker = team(ofInstalled: app) else { throw Problem("the maker of \(app.name) is not known") }
    guard team(ofNew: url) == maker else { throw Problem("\(app.name) \(new.version) is damaged or from another maker") }
    let file = work.appendingPathComponent("download")
    let p = Process()
    p.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
    // level 1: half the time (800 MB: 20 instead of 42 s) for a file 7 % larger; somebody is waiting for it
    p.arguments = ["-c", "-k", "--zlibCompressionLevel", "1", "--sequesterRsrc", "--keepParent", url.path, file.path]
    try p.run(); p.waitUntilExit()
    guard p.terminationStatus == 0 else { throw Problem("\(app.name) \(new.version) could not be packed") }
    let safe = "\(url.deletingPathExtension().lastPathComponent)-\(new.version)".replacingOccurrences(of: "/", with: "-")
    return New(file: file, name: safe + ".zip", version: new.version, build: new.build)
}

// MARK: what was saved

struct Saved: Codable { let build: String, file: String }
func note(_ app: ConvertedApp) -> URL { updates.appendingPathComponent(app.id.replacingOccurrences(of: "/", with: "-") + ".json") }
func saved(_ app: ConvertedApp) -> Saved? { (try? Data(contentsOf: note(app))).flatMap { try? JSONDecoder().decode(Saved.self, from: $0) } }

/// Asked for once more: the file is still there, or it was removed and that is the answer
func again(_ s: Saved, _ version: String) -> New? {
    files.fileExists(atPath: s.file) ? New(file: URL(fileURLWithPath: s.file), name: "", version: version, build: s.build, before: true) : nil
}

/// Marks the file as downloaded and moves it to Downloads, never anywhere else: a file in a hidden folder would only take space
func putAway(_ file: URL, as name: String) throws -> URL {
    let mark = "0081;\(String(Int(Date().timeIntervalSince1970), radix: 16));Apple Silicon App Converter;"
    guard mark.withCString({ setxattr(file.path, "com.apple.quarantine", $0, strlen($0), 0, 0) }) == 0 else { throw Problem("the file could not be marked as downloaded") }
    try? files.setAttributes([.posixPermissions: 0o644], ofItemAtPath: file.path)
    let dot = name.lowercased().range(of: #"(\.tar)?\.[a-z0-9]+$"#, options: .regularExpression)?.lowerBound ?? name.endIndex
    for k in 1...50 {
        let to = downloads.appendingPathComponent(k == 1 ? name : "\(name[..<dot]) (\(k))\(name[dot...])")
        if renamex_np(file.path, to.path, UInt32(RENAME_EXCL)) == 0 { return to }
        let e = errno
        if e == EEXIST { continue }
        if e == EXDEV, (try? files.copyItem(at: file, to: to)) != nil { return to }
        if e == EPERM || e == EACCES { throw Problem("macOS did not allow access to the Downloads folder (System Settings > Privacy & Security > Files & Folders)") }
        break
    }
    throw Problem("the file could not be put into the Downloads folder")
}

// MARK: the window

func converterApp() -> URL? {
    let p = Process(), out = Pipe()
    p.executableURL = URL(fileURLWithPath: "/bin/bash"); p.arguments = [support.appendingPathComponent("converter/where.sh").path]
    p.standardOutput = out
    guard (try? p.run()) != nil else { return nil }
    let path = String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
    return path.isEmpty ? nil : URL(fileURLWithPath: path)
}

/// A small panel in the corner of the screen: it takes neither the keyboard nor a click elsewhere, and goes away by itself.
/// The work is done on another thread meanwhile (whileShowing).
final class Corner: NSObject {
    private static var panel: NSPanel?
    private static let me = Corner()
    private static var chosen = false
    static var busy: Bool { panel != nil }   // on the main thread
    static func show(_ app: ConvertedApp, _ title: String, _ text: String, busy: Bool = true, button: String? = nil) {
        guard !quiet else { return }
        DispatchQueue.main.async {
            panel?.close()
            let p = NSPanel(contentRect: .zero, styleMask: [.titled, .closable, .nonactivatingPanel, .fullSizeContentView], backing: .buffered, defer: false)
            p.titleVisibility = .hidden; p.titlebarAppearsTransparent = true; p.isReleasedWhenClosed = false
            p.level = .floating; p.hidesOnDeactivate = false; p.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
            let icon = NSImageView(image: NSWorkspace.shared.icon(forFile: app.url.path))
            icon.widthAnchor.constraint(equalToConstant: 48).isActive = true; icon.heightAnchor.constraint(equalToConstant: 48).isActive = true
            let head = NSTextField(labelWithString: title); head.font = .boldSystemFont(ofSize: 13)
            let body = NSTextField(wrappingLabelWithString: text); body.font = .systemFont(ofSize: 11); body.textColor = .secondaryLabelColor
            body.preferredMaxLayoutWidth = 270
            let column = NSStackView(views: [head, body]); column.orientation = .vertical; column.alignment = .leading; column.spacing = 4
            if busy {
                let bar = NSProgressIndicator(); bar.style = .bar; bar.isIndeterminate = true; bar.startAnimation(nil)
                bar.widthAnchor.constraint(equalToConstant: 270).isActive = true; column.addArrangedSubview(bar)
            }
            if let button { column.addArrangedSubview(NSButton(title: button, target: me, action: #selector(press))) }
            let row = NSStackView(views: [icon, column]); row.alignment = .top; row.spacing = 12
            row.edgeInsets = NSEdgeInsets(top: 24, left: 16, bottom: 16, right: 16)
            p.contentView = row; p.setContentSize(row.fittingSize)
            if let s = NSScreen.main?.visibleFrame { p.setFrameTopLeftPoint(NSPoint(x: s.maxX - p.frame.width - 16, y: s.maxY - 16)) }
            p.orderFrontRegardless(); panel = p
        }
    }
    static func close() { DispatchQueue.main.async { panel?.close(); panel = nil } }
    @objc private func press() { Corner.chosen = true }
    /// True: the button was pressed. False: closed, or nobody did anything for so long.
    static func wait(seconds: Double) -> Bool {
        let end = Date().addingTimeInterval(seconds)
        turn { !chosen && Date() < end && (panel?.isVisible ?? true) }
        close(); turn { panel != nil }
        return chosen
    }
    private static func turn(while on: () -> Bool) {
        while on() { if let e = NSApp.nextEvent(matching: .any, until: Date().addingTimeInterval(0.1), inMode: .default, dequeue: true) { NSApp.sendEvent(e) } }
    }
    static func whileShowing<T>(_ work: @escaping () throws -> T) throws -> T {
        if quiet { return try work() }
        NSApplication.shared.setActivationPolicy(.accessory); NSApp.finishLaunching()
        var result: Result<T, Error>?
        Thread { let r = Result { try work() }; DispatchQueue.main.async { result = r } }.start()
        turn { result == nil }
        return try result!.get()
    }
}

/// atOnce: the button in the corner has been pressed already
func tell(_ app: ConvertedApp, _ version: String, _ file: URL, atOnce: Bool = false) {
    let a = NSApplication.shared
    a.setActivationPolicy(.accessory)
    func running() -> [NSRunningApplication] { NSRunningApplication.runningApplications(withBundleIdentifier: app.id).filter { $0.bundleURL?.resolvingSymlinksInPath() == app.url.resolvingSymlinksInPath() } }
    let converter = converterApp(), open = !running().isEmpty
    if atOnce, converter == nil { NSWorkspace.shared.activateFileViewerSelecting([file]); return }
    if !atOnce {
    let w = NSAlert()
    w.icon = NSWorkspace.shared.icon(forFile: app.url.path)
    w.messageText = "\(app.name) \(version) is ready to convert"
    w.informativeText = "The new version is saved as “\(file.lastPathComponent)” in your Downloads folder. "
        + "It is made for Apple silicon, so it has to be converted before it runs on this Mac. Until then you can keep using the version you have."
    if converter != nil { w.addButton(withTitle: open ? "Quit \(app.name) and Convert" : "Convert") }
    w.addButton(withTitle: "Later"); w.addButton(withTitle: "Show in Finder")
    w.window.level = .floating       // seen, without taking the keyboard from what the user is doing
    var answer = w.runModal().rawValue
    if converter == nil { answer += 1 }
    if answer == NSApplication.ModalResponse.alertThirdButtonReturn.rawValue { NSWorkspace.shared.activateFileViewerSelecting([file]); return }
    guard answer == NSApplication.ModalResponse.alertFirstButtonReturn.rawValue else { return }
    }
    guard let converter else { return }
    running().forEach { $0.terminate() }          // as with Quit in its menu: it may ask to save something
    let end = Date().addingTimeInterval(120)
    while !running().isEmpty, Date() < end { RunLoop.current.run(until: Date().addingTimeInterval(0.3)) }
    var opened = false
    NSWorkspace.shared.open([file], withApplicationAt: converter, configuration: .init()) { _, e in
        if let e { log("the converter did not open: \(e.localizedDescription)") }
        DispatchQueue.main.async { opened = true }
    }
    while !opened { RunLoop.current.run(until: Date().addingTimeInterval(0.2)) }
}

// MARK: start

/// Goes on in a process of its own: the app or launchd that started this one may end, and must not wait.
func goOnAlone() -> Never {
    var how: posix_spawnattr_t?, pid = pid_t()
    posix_spawnattr_init(&how)
    posix_spawnattr_setflags(&how, Int16(POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT))
    var me = [CChar](repeating: 0, count: Int(PATH_MAX)), n = UInt32(PATH_MAX)
    _NSGetExecutablePath(&me, &n)
    var args = ([CommandLine.arguments[0], "--alone"] + CommandLine.arguments.dropFirst()).map { strdup($0) } + [nil]
    exit(posix_spawn(&pid, me, nil, &how, &args, environ) == 0 ? 0 : 1)
}

var words = Array(CommandLine.arguments.dropFirst()), alone = false
while let w = words.first, w.hasPrefix("--") {
    words.removeFirst()
    switch w {
    case "--quiet": quiet = true
    case "--alone": alone = true
    case "--support": support = URL(fileURLWithPath: words.removeFirst())
    case "--downloads": downloads = URL(fileURLWithPath: words.removeFirst())
    case "--trash": trash = URL(fileURLWithPath: words.removeFirst())
    default: exit(64)
    }
}
guard getuid() != 0, words.count == (words.first == "unpacked" ? 3 : 2), ["sparkle", "unpacked"].contains(words[0]) else { exit(64) }
if !quiet && !alone { goOnAlone() }
try? files.createDirectory(at: updates, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])

let work = updates.appendingPathComponent("work.\(getpid())")
/// The copy the translator made lies in a folder of ours, which goes away with it.
let copy = words[0] == "unpacked" ? URL(fileURLWithPath: words[2]).deletingLastPathComponent().resolvingSymlinksInPath() : nil
func clean() {
    try? files.removeItem(at: work)
    if let copy, copy.lastPathComponent.hasPrefix("new."), copy.deletingLastPathComponent().path == updates.resolvingSymlinksInPath().path { try? files.removeItem(at: copy) }
}
/// Left behind by one that was stopped: the number in the name is its process.
for f in (try? files.contentsOfDirectory(at: updates, includingPropertiesForKeys: nil)) ?? [] {
    let p = f.lastPathComponent.split(separator: ".")
    if p.count >= 2, p[0] == "work" || p[0] == "new", let pid = pid_t(p[1]), kill(pid, 0) != 0, errno == ESRCH, f.lastPathComponent != copy?.lastPathComponent { try? files.removeItem(at: f) }
}

var status: Int32 = 0
do {
    let app = try ConvertedApp(URL(fileURLWithPath: words[1]))
    // One at a time for one app: Sparkle tries again every few hours, Squirrel at every start.
    let lock = open(note(app).path + ".lock", O_CREAT | O_RDWR | O_CLOEXEC, 0o600)
    guard lock >= 0, flock(lock, LOCK_EX | LOCK_NB) == 0 else { log("\(app.name): already at work"); clean(); exit(0) }
    try files.createDirectory(at: work, withIntermediateDirectories: true)
    let got = try Corner.whileShowing { words[0] == "sparkle" ? try fromFeed(app, work: work) : try fromUnpacked(app, URL(fileURLWithPath: words[2]), work: work) }
    if let got, got.before {
        clean()
        flock(lock, LOCK_UN)
        if !quiet {   // some apps try at every start: a reminder that goes away by itself, no window to answer
            Corner.show(app, "\(app.name) \(got.version) is ready to convert", "It is in your Downloads folder already. It has to be converted before it runs on this Mac.",
                        busy: false, button: "Quit \(app.name) and Convert")
            if Corner.wait(seconds: 25) { tell(app, got.version, got.file, atOnce: true) }
        }
    } else if let got {
        let place = try putAway(got.file, as: got.name)
        if let older = saved(app)?.file, older != place.path, files.fileExists(atPath: older) {
            let old = URL(fileURLWithPath: older)
            if let trash { try? files.moveItem(at: old, to: trash.appendingPathComponent(old.lastPathComponent)) } else { try? files.trashItem(at: old, resultingItemURL: nil) }
        }
        try JSONEncoder().encode(Saved(build: got.build, file: place.path)).write(to: note(app), options: .atomic)
        log("SAVED: \(place.path)")
        clean()
        flock(lock, LOCK_UN)
        Corner.close()
        if !quiet { tell(app, got.version, place) }
    }
} catch {
    log("NOT SAVED: \((error as? Problem)?.text ?? error.localizedDescription)")
    status = 1
    clean()
    if !quiet, Corner.busy, let app = try? ConvertedApp(URL(fileURLWithPath: words[1])) {
        Corner.show(app, "The new \(app.name) was not saved", (error as? Problem)?.text ?? error.localizedDescription, busy: false)
        _ = Corner.wait(seconds: 25)
    }
}
clean()
exit(status)
