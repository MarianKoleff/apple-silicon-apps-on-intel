// Apple Silicon App Converter: the window. The work is done by prepare-app.sh, whose output lines this reads.
import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct Finished {
    var app: URL
    var warning: String?
    var replaced = false        // an earlier converted copy went to the Trash
}

enum Phase {
    case waiting
    case working
    case done(Finished)
    case nothingToDo(String)
    case failed(String)
}

enum Original {                 // what to do with the app that was converted
    case none                   // on a disk image, or not removable: nothing to ask
    case ask, removing, removed, kept
    case problem(String)
}

let support = URL(fileURLWithPath: (ProcessInfo.processInfo.environment["HOME"] ?? NSHomeDirectory()) + "/Library/Application Support/Intel-Hao-Xcode27")

@MainActor
final class Converter: ObservableObject {
    static let shared = Converter()
    @Published var phase = Phase.waiting
    @Published var source: URL?
    @Published var fraction = 0.0
    @Published var step = ""
    @Published var log = ""
    @Published var original = Original.none
    @Published var originalSize = ""
    @Published var waiting: [URL] = []
    private var process: Process?
    private var cancelled = false
    private var pending = ""

    /// A downloaded file with one app in it: prepare-app.sh unpacks it and says how the app is called.
    static let packed = [".zip", ".dmg", ".tar.gz", ".tgz", ".tar.xz", ".tar.bz2", ".tbz"]
    static func isPacked(_ u: URL) -> Bool { packed.contains { u.lastPathComponent.lowercased().hasSuffix($0) } }
    @Published private var inside = ""
    var fromFile: Bool { source.map(Self.isPacked) ?? false }

    var name: String { inside.isEmpty ? source?.deletingPathExtension().lastPathComponent ?? "" : inside }
    var busy: Bool { if case .working = phase { return true } else { return false } }

    /// Apps that were dropped, chosen or opened with this app: one after the other.
    func add(_ urls: [URL]) {
        let apps = urls.filter { $0.pathExtension == "app" || Self.isPacked($0) }
        guard !apps.isEmpty else {
            if !busy { source = urls.first; inside = ""; log = ""; phase = .failed("That is not a Mac app. Choose something whose name ends in .app, or the .zip or .dmg file it came in.") }
            return
        }
        waiting += apps
        if !busy { next() }
    }

    func next() {
        guard !waiting.isEmpty else { phase = .waiting; source = nil; inside = ""; return }
        start(waiting.removeFirst())
    }

    private func start(_ url: URL) {
        source = url; inside = ""; fraction = 0; step = "Starting"; log = ""; pending = ""; cancelled = false; original = .none; phase = .working
        // Moved to another folder while it is open: then the copy of the scripts in the Library does the work.
        let scripts = [Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/prepare-app.sh"), support.appendingPathComponent("converter/prepare-app.sh")]
        guard let script = scripts.first(where: { FileManager.default.fileExists(atPath: $0.path) })?.path else { phase = .failed("The converter is incomplete. Install it again."); return }
        let p = Process(), pipe = Pipe()
        p.executableURL = URL(fileURLWithPath: "/bin/bash")
        p.arguments = [script, "--progress", url.path]
        p.standardOutput = pipe; p.standardError = pipe; p.standardInput = FileHandle.nullDevice
        do { try p.run() } catch { phase = .failed(error.localizedDescription); return }
        process = p
        Task.detached {     // to the end of the output, then the result
            let h = pipe.fileHandleForReading
            while true {
                let d = h.availableData
                if d.isEmpty { break }
                let s = String(decoding: d, as: UTF8.self)
                await self.read(s)
            }
            p.waitUntilExit()
            await self.ended()
        }
    }

    private func read(_ s: String) {
        pending += s
        var lines = pending.components(separatedBy: "\n")
        pending = lines.removeLast()
        for l in lines {
            if l.hasPrefix("@P ") {
                let w = l.split(separator: " ", maxSplits: 2)
                if w.count == 3 { fraction = max(fraction, Double(w[1]) ?? 0); step = String(w[2]) }
            } else if l.hasPrefix("@N ") { inside = String(l.dropFirst(3)) } else { log += l + "\n" }
        }
    }

    private func value(_ key: String) -> String? {
        log.components(separatedBy: "\n").last { $0.hasPrefix(key + ": ") }.map { String($0.dropFirst(key.count + 2)) }
    }

    private func ended() {
        process = nil
        if !pending.isEmpty { log += pending; pending = "" }
        writeLog()
        if cancelled { waiting = []; phase = .waiting; source = nil; return }
        if let path = value("DONE") {
            var f = Finished(app: URL(fileURLWithPath: path), warning: value("WARNING"))
            if let old = value("REPLACED") {
                f.replaced = (try? FileManager.default.trashItem(at: URL(fileURLWithPath: old), resultingItemURL: nil)) != nil
            }
            phase = .done(f)
            askAboutOriginal()
        } else if let t = value("ALREADY") ?? value("NATIVE") {
            phase = .nothingToDo(t)
        } else {
            phase = .failed(value("FAILED") ?? "The conversion stopped unexpectedly.")
        }
        if !NSApp.isActive { NSApp.requestUserAttention(.informationalRequest) }
    }

    func cancel() { cancelled = true; step = "Stopping"; process?.terminate() }

    // MARK: the original app

    private func askAboutOriginal() {
        guard let s = source, !s.path.hasPrefix("/Volumes/"), !s.path.hasPrefix("/System/") else { return }
        original = .ask
        originalSize = ""
        Task.detached {
            let keys: Set<URLResourceKey> = [.totalFileAllocatedSizeKey]
            var bytes = (try? s.resourceValues(forKeys: keys))?.totalFileAllocatedSize ?? 0
            if let e = FileManager.default.enumerator(at: s, includingPropertiesForKeys: Array(keys)) {
                while let u = e.nextObject() as? URL { bytes += (try? u.resourceValues(forKeys: keys))?.totalFileAllocatedSize ?? 0 }
            }
            let text = ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file)
            await MainActor.run { if self.source == s { self.originalSize = text } }
        }
    }

    func keepOriginal() { original = .kept }

    /// To the Trash, never deleted outright. Then the converted app gets the original's name, if it had to take another one.
    func removeOriginal() {
        guard let s = source, case .done(var f) = phase else { return }
        if NSWorkspace.shared.runningApplications.contains(where: { $0.bundleURL?.resolvingSymlinksInPath() == s.resolvingSymlinksInPath() }) {
            original = .problem("\(name) is open. Quit it, then try again."); return
        }
        original = .removing
        NSWorkspace.shared.recycle([s]) { _, error in
            Task { @MainActor in
                if error != nil || FileManager.default.fileExists(atPath: s.path) {
                    self.original = .problem("macOS did not allow it. You can drag the original to the Trash in Finder."); return
                }
                if f.app.deletingLastPathComponent().path == s.deletingLastPathComponent().path, s.pathExtension == "app", f.app.lastPathComponent != s.lastPathComponent,
                   (try? FileManager.default.moveItem(at: f.app, to: s)) != nil {
                    f.app = s
                    self.phase = .done(f)
                }
                self.original = .removed
            }
        }
    }

    // MARK: other

    func choose() {
        let p = NSOpenPanel()
        p.message = "Choose an Apple silicon app to convert, or the .zip or .dmg file it came in"
        p.prompt = "Convert"
        p.allowedContentTypes = [.applicationBundle, .zip, .diskImage, .gzip, .bz2] + (UTType("org.tukaani.xz-archive").map { [$0] } ?? [])
        p.allowsMultipleSelection = true
        p.directoryURL = URL(fileURLWithPath: "/Applications")
        if p.runModal() == .OK { add(p.urls) }
    }

    static let logFile = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/HaoApps/convert.log")
    private func writeLog() {
        try? FileManager.default.createDirectory(at: Self.logFile.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? "\(Date()) \(source?.path ?? "")\n\(log)".write(to: Self.logFile, atomically: true, encoding: .utf8)
    }

    /// What the installer puts in place; without it converted apps do not start.
    var librariesMissing: Bool {
        !FileManager.default.fileExists(atPath: NSHomeDirectory() + "/Library/Application Support/Intel-Hao-Xcode27/guest-root/System/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e")
    }
}

// MARK: - Views

struct AppPicture: View {
    let url: URL?
    var size: CGFloat = 96
    var body: some View {
        Image(nsImage: url.map { NSWorkspace.shared.icon(forFile: $0.path) } ?? NSApp.applicationIconImage)
            .resizable().frame(width: size, height: size).accessibilityHidden(true)
    }
}

struct WaitingView: View {
    @EnvironmentObject var c: Converter
    let over: Bool
    var body: some View {
        VStack(spacing: 14) {
            Image(systemName: "square.and.arrow.down").font(.system(size: 44, weight: .light))
                .foregroundStyle(over ? Color.accentColor : .secondary).accessibilityHidden(true)
            Text("Drag an Apple silicon app here").font(.title2.weight(.medium))
            Text("or the .zip or .dmg file it came in").foregroundStyle(.secondary)
            Button("Choose App…") { c.choose() }.controlSize(.large).keyboardShortcut(.defaultAction)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(RoundedRectangle(cornerRadius: 16).fill(over ? Color.accentColor.opacity(0.12) : Color.primary.opacity(0.03)))
        .overlay(RoundedRectangle(cornerRadius: 16)
            .strokeBorder(over ? Color.accentColor : Color.secondary.opacity(0.45), style: StrokeStyle(lineWidth: 2, dash: [8, 6])))
        .padding(.bottom, 2)
    }
}

struct WorkingView: View {
    @EnvironmentObject var c: Converter
    var body: some View {
        VStack(spacing: 16) {
            Spacer()
            AppPicture(url: c.source)
            Text("Converting \(c.name)").font(.title2.weight(.semibold))
            VStack(alignment: .leading, spacing: 6) {
                ProgressView(value: c.fraction).accessibilityLabel("Conversion progress")
                HStack {
                    Text(c.step).lineLimit(1).truncationMode(.middle)
                    Spacer()
                    Text("\(Int(c.fraction * 100)) %").monospacedDigit()
                }.font(.callout).foregroundStyle(.secondary)
            }.frame(width: 380)
            if !c.waiting.isEmpty { Text("\(c.waiting.count) more waiting").font(.callout).foregroundStyle(.secondary) }
            Spacer()
            Button("Cancel") { c.cancel() }.keyboardShortcut(.cancelAction)
        }
    }
}

struct DoneView: View {
    @EnvironmentObject var c: Converter
    let f: Finished
    private var folder: String {
        let d = f.app.deletingLastPathComponent()
        return d.path == "/Applications" ? "the Applications folder" : d.lastPathComponent == "Desktop" ? "the Desktop, because the Applications folder is not allowed" : d.path
    }
    var body: some View {
        VStack(spacing: 12) {
            Spacer(minLength: 0)
            AppPicture(url: f.app, size: 84).overlay(alignment: .bottomTrailing) {
                Image(systemName: "checkmark.circle.fill").font(.system(size: 28)).foregroundStyle(.white, .green)
            }
            Text("\(c.name) is ready").font(.title2.weight(.semibold))
            Text("Saved as “\(f.app.deletingPathExtension().lastPathComponent)” in \(folder).\(f.replaced ? " The earlier converted copy is in the Trash." : "")")
                .foregroundStyle(.secondary).multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true)
            if let w = f.warning { Label(w, systemImage: "exclamationmark.triangle").font(.callout).foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true) }
            OriginalView()
            Spacer(minLength: 0)
            HStack {
                Button(c.waiting.isEmpty ? "Convert Another…" : "Convert Next (\(c.waiting.count))") { c.next() }
                Spacer()
                Button("Show in Finder") { NSWorkspace.shared.activateFileViewerSelecting([f.app]) }
                Button("Open \(c.name)") { NSWorkspace.shared.openApplication(at: f.app, configuration: .init()) }.keyboardShortcut(.defaultAction)
            }
        }
    }
}

struct OriginalView: View {
    @EnvironmentObject var c: Converter
    var body: some View {
        switch c.original {
        case .none: EmptyView()
        case .ask:
            card {
                Text(c.fromFile ? "Remove the downloaded file?" : "Remove the original app?").font(.headline)
                Text("\(c.fromFile ? "“\(c.source?.lastPathComponent ?? "")”" : "The original \(c.name)")\(c.originalSize.isEmpty ? "" : " (\(c.originalSize))") \(c.fromFile ? "is no longer needed" : "cannot run on this Mac"). It goes to the Trash, so you can still get it back.")
                    .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                HStack { Spacer(); Button("Keep It") { c.keepOriginal() }; Button("Move to Trash", role: .destructive) { c.removeOriginal() } }
            }
        case .removing: ProgressView().controlSize(.small)
        case .removed: Label("The original is in the Trash.", systemImage: "trash").foregroundStyle(.secondary)
        case .kept: Label("The original was kept.", systemImage: "checkmark").foregroundStyle(.secondary)
        case .problem(let t):
            card {
                Label(t, systemImage: "exclamationmark.triangle").fixedSize(horizontal: false, vertical: true)
                HStack { Spacer(); Button("Keep It") { c.keepOriginal() }; Button("Try Again") { c.removeOriginal() } }
            }
        }
    }
    private func card<V: View>(@ViewBuilder _ v: () -> V) -> some View {
        VStack(alignment: .leading, spacing: 8, content: v).padding(12).frame(width: 400)
            .background(RoundedRectangle(cornerRadius: 10).fill(Color.primary.opacity(0.05)))
    }
}

struct MessageView: View {
    @EnvironmentObject var c: Converter
    let title: String, text: String, symbol: String, colour: Color
    var details = false
    @State private var open = false
    var body: some View {
        VStack(spacing: 14) {
            Spacer(minLength: 0)
            AppPicture(url: c.source, size: 72).overlay(alignment: .bottomTrailing) { Image(systemName: symbol).font(.system(size: 26)).foregroundStyle(.white, colour) }
            Text(title).font(.title2.weight(.semibold)).multilineTextAlignment(.center)
            Text(text).foregroundStyle(.secondary).multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true).frame(maxWidth: 420)
            if details, !c.log.isEmpty {
                DisclosureGroup("Details", isExpanded: $open) {
                    ScrollView { Text(c.log).font(.caption.monospaced()).textSelection(.enabled).frame(maxWidth: .infinity, alignment: .leading).padding(6) }
                        .frame(height: 110).background(RoundedRectangle(cornerRadius: 6).fill(Color.primary.opacity(0.05)))
                }.frame(width: 420)
            }
            Spacer(minLength: 0)
            HStack {
                if details { Button("Show Log in Finder") { NSWorkspace.shared.activateFileViewerSelecting([Converter.logFile]) } }
                Spacer()
                Button(c.waiting.isEmpty ? "Choose Another App" : "Convert Next (\(c.waiting.count))") { c.next() }.keyboardShortcut(.defaultAction)
            }
        }
    }
}

struct ContentView: View {
    @EnvironmentObject var c: Converter
    @State private var over = false
    var body: some View {
        VStack(spacing: 12) {
            Group {
                switch c.phase {
                case .waiting: WaitingView(over: over)
                case .working: WorkingView()
                case .done(let f): DoneView(f: f)
                case .nothingToDo(let t): MessageView(title: "Nothing to convert", text: t, symbol: "checkmark.circle.fill", colour: .green)
                case .failed(let t): MessageView(title: c.name.isEmpty ? "That did not work" : "\(c.name) was not converted", text: t, symbol: "xmark.circle.fill", colour: .red, details: true)
                }
            }.frame(maxWidth: .infinity, maxHeight: .infinity)
            if case .waiting = c.phase {
                if c.librariesMissing {
                    Label("Apple's ARM system libraries are missing. Run “Install Apple Silicon Apps on Intel Mac” first.", systemImage: "exclamationmark.triangle")
                        .font(.callout).foregroundStyle(.orange)
                } else {
                    Text("The converted app is saved in the Applications folder. The original is not changed.").font(.callout).foregroundStyle(.secondary)
                }
            }
        }
        .padding(20).frame(width: 520, height: 430)
        .onChange(of: c.busy) { _, b in NSApp.windows.forEach { $0.standardWindowButton(.closeButton)?.isEnabled = !b } }   // Cancel or Quit
        .onDrop(of: [.fileURL], isTargeted: $over) { items in
            guard !items.isEmpty else { return false }
            let g = DispatchGroup(); let q = DispatchQueue(label: "drop"); var urls: [URL] = []
            for i in items {
                g.enter()
                _ = i.loadObject(ofClass: URL.self) { u, _ in q.async { if let u { urls.append(u) }; g.leave() } }
            }
            g.notify(queue: .main) { let u = q.sync { urls }; Task { @MainActor in c.add(u) } }
            return true
        }
    }
}

final class Delegate: NSObject, NSApplicationDelegate {
    func application(_ application: NSApplication, open urls: [URL]) { MainActor.assumeIsolated { Converter.shared.add(urls) } }
    /// Notes where the app is, so that the installer finds it in any folder (where.sh). Not for a build in the source folder.
    func applicationDidFinishLaunching(_ notification: Notification) {
        let me = Bundle.main.bundleURL, files = FileManager.default
        guard !me.path.contains("/AppTranslocation/"),
              !files.fileExists(atPath: me.deletingLastPathComponent().deletingLastPathComponent().path + "/scripts/build.sh") else { return }
        try? files.createDirectory(at: support, withIntermediateDirectories: true)
        try? Data((me.path + "\n").utf8).write(to: support.appendingPathComponent("converter-app"), options: .atomic)
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        MainActor.assumeIsolated {
            guard Converter.shared.busy else { return .terminateNow }
            let a = NSAlert()
            a.messageText = "Stop converting \(Converter.shared.name)?"
            a.informativeText = "The unfinished copy is removed. The original is not changed."
            a.addButton(withTitle: "Continue Converting"); a.addButton(withTitle: "Stop and Quit")
            if a.runModal() == .alertFirstButtonReturn { return .terminateCancel }
            Converter.shared.cancel()
            return .terminateNow
        }
    }
}

@main
struct ConverterApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    var body: some Scene {
        Window("Apple Silicon App Converter", id: "main") { ContentView().environmentObject(Converter.shared) }
            .windowResizability(.contentSize)
            .commands {
                CommandGroup(replacing: .newItem) { Button("Choose App…") { Converter.shared.choose() }.keyboardShortcut("o").disabled(Converter.shared.busy) }
                CommandGroup(replacing: .help) { }
            }
    }
}
